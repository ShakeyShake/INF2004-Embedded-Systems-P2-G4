/* LOCKINA power soak: test 2.3 without a multimeter.
 *
 * Same moves as selftest P8 (200 pan moves of +/-20 deg, radar on), but
 * the Pico measures its own supply: VSYS through the Pico W's 3:1
 * divider on GPIO29 (ADC3), sampled every loop.
 *   VSYS ~ USB 5 V minus the ~0.3 V schottky
 *   servo V+ = VUSB - 0.4 V (Robo Pico datasheet table 2), so ~0.1 V under VSYS
 * Not as exact as a meter - the adc reference is the 3V3 rail - but a dip
 * from the servo shows up clearly.
 *
 * Log lines (115200, USB):
 *   BOOT reset=<reason>
 *   IDLE vsys_avg_mv=<n> vsys_min_mv=<n>
 *   MOVES n=<n> vsys_avg_mv=<n> vsys_min_mv=<n> radar_faults=<n>
 *   RESULT ...
 */
#include <inttypes.h>
#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/adc.h"

#include "health.h"
#include "lockina_config.h"
#include "radar.h"
#include "servo.h"

#define VSYS_PIN        29U
#define VSYS_ADC_INPUT  3U
/* gpio25 is the wifi chip's cs on the Pico W - held high so it ignores
 * the clock line we borrow for the adc. wifi is never started here
 */
#define WL_CS_PIN       25U
#define IDLE_US         5000000ULL
#define MOVES           200U
#define REPORT_EVERY    20U
#define MOVE_DDEG       200

typedef struct {
    uint64_t sum;
    uint32_t n;
    uint32_t min;
} acc_t;

static void acc_reset(acc_t *a)
{
    a->sum = 0U;
    a->n = 0U;
    a->min = 0xFFFFFFFFU;
}

static void acc_add(acc_t *a, uint32_t mv)
{
    a->sum += mv;
    ++a->n;
    if (mv < a->min) {
        a->min = mv;
    }
}

static uint32_t acc_avg(const acc_t *a)
{
    return (a->n == 0U) ? 0U : (uint32_t)(a->sum / a->n);
}

static uint32_t vsys_mv(void)
{
    uint32_t raw = adc_read();
    return (raw * 3U * 3300U) / 4096U;
}

int main(void)
{
    stdio_init_all();
    reset_info_t boot = health_boot();
    gpio_init(WL_CS_PIN);
    gpio_set_dir(WL_CS_PIN, GPIO_OUT);
    gpio_put(WL_CS_PIN, 1);
    adc_init();
    adc_gpio_init(VSYS_PIN);
    adc_select_input(VSYS_ADC_INPUT);
    radar_init();
    servo_init();
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
    servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    servo_set_target(SERVO_PAN, 0);
    int app_health = health_register("power_soak");
    health_start_watchdog();

    enum { WAIT, IDLE, RUN, DONE } phase = WAIT;
    acc_t idle;
    acc_t block;
    acc_t moving;
    acc_reset(&idle);
    acc_reset(&block);
    acc_reset(&moving);
    uint32_t moves = 0U;
    uint64_t phase_end_us = 3000000ULL;
    uint64_t next_move_us = 0U;
    uint64_t start_us = 0U;
    radar_stats_t base;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);
        health_poll(now_us);
        radar_poll(now_us);
        servo_poll(now_us);
        ld2450_report_t rep;
        while (radar_next_report(&rep, NULL)) {
            /* drained so the report queue doesn't count drops */
        }
        uint32_t mv = vsys_mv();

        switch (phase) {
        case WAIT:
            if (now_us >= phase_end_us) {
                printf("\nBOOT reset=%s\n", health_reset_name(boot.reason));
                printf("POWER SOAK: 5 s idle, then %u pan moves of +/-%d deg"
                       " at %d deg/s with the radar on. Keep the head clear.\n",
                       MOVES, MOVE_DDEG / 10, SERVO_MAX_DEG_PER_S);
                phase = IDLE;
                phase_end_us = now_us + IDLE_US;
            }
            break;
        case IDLE:
            acc_add(&idle, mv);
            if (now_us >= phase_end_us) {
                printf("IDLE vsys_avg_mv=%" PRIu32 " vsys_min_mv=%" PRIu32 "\n",
                       acc_avg(&idle), idle.min);
                base = radar_stats();
                start_us = now_us;
                next_move_us = now_us;
                phase = RUN;
            }
            break;
        case RUN:
            acc_add(&block, mv);
            acc_add(&moving, mv);
            if (servo_moving(SERVO_PAN) || (now_us < next_move_us)) {
                break;
            }
            if ((moves > 0U) && ((moves % REPORT_EVERY) == 0U)
                && (block.n > 0U)) {
                printf("MOVES n=%" PRIu32 " vsys_avg_mv=%" PRIu32
                       " vsys_min_mv=%" PRIu32 " radar_faults=%" PRIu32 "\n",
                       moves, acc_avg(&block), block.min,
                       radar_stats().faults - base.faults);
                acc_reset(&block);
            }
            if (moves >= MOVES) {
                radar_stats_t r = radar_stats();
                uint32_t drop = (idle.min > moving.min)
                    ? (idle.min - moving.min) : 0U;
                printf("RESULT %s moves=%" PRIu32 " seconds=%" PRIu32
                       " idle_avg_mv=%" PRIu32 " idle_min_mv=%" PRIu32
                       " move_avg_mv=%" PRIu32 " move_min_mv=%" PRIu32
                       " dip_mv=%" PRIu32 " servo_v_min_est_mv=%" PRIu32
                       " radar_frames=%" PRIu32 " radar_faults=%" PRIu32 "\n",
                       ((r.faults == base.faults) && (moving.min >= 4300U))
                           ? "PASS" : "CHECK",
                       moves, (uint32_t)((now_us - start_us) / 1000000U),
                       acc_avg(&idle), idle.min, acc_avg(&moving), moving.min,
                       drop, (moving.min > 100U) ? (moving.min - 100U) : 0U,
                       r.frames - base.frames, r.faults - base.faults);
                servo_set_target(SERVO_PAN, 0);
                phase = DONE;
                break;
            }
            servo_set_target(SERVO_PAN, ((moves % 2U) == 0U) ? MOVE_DDEG
                                                             : -MOVE_DDEG);
            ++moves;
            next_move_us = now_us + 200000U;
            break;
        default:
            break;
        }
    }
}
