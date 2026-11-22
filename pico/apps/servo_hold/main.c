/* LOCKINA servo hold: finds where the pan servo buzzes.
 *
 * Holds the head at each angle in positions[] for HOLD_US and prints
 * the angle and pulse. Listen at each step and note where the hum starts.
 * Button A: next step now. Button B: servo off (pulse stopped) until the
 * next step - if the hum stops when the head is pushed by the cables, the
 * servo is fighting them.
 *
 * Log lines (115200, USB):
 *   HOLD step=<n> head=<+ddeg> side=<left|right|centre> pulse_us=<us>
 *   OFF  head=<+ddeg>
 *   DONE
 */
#include <inttypes.h>
#include <stdio.h>

#include "pico/stdlib.h"

#include "buttons.h"
#include "event_queue.h"
#include "feedback.h"
#include "health.h"
#include "lockina_config.h"
#include "servo.h"

#define GET_READY_US   5000000ULL
#define HOLD_US        8000000ULL

/* + = user's left (same as TRACK/LOCKINA heading=) */
static const int32_t positions[] = {
    0, 150, 300, 375, SERVO_PAN_LIMIT_DDEG, 0,
    -150, -300, -375, -SERVO_PAN_LIMIT_DDEG, 0
};
#define POSITION_COUNT (sizeof(positions) / sizeof(positions[0]))

static const char *side(int32_t ddeg)
{
    if (ddeg > 0) {
        return "left";
    }
    return (ddeg < 0) ? "right" : "centre";
}

int main(void)
{
    stdio_init_all();
    reset_info_t boot = health_boot();
    events_init();
    buttons_init();
    feedback_init();
    servo_init();
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
    servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    servo_set_target(SERVO_PAN, 0);
    int app_health = health_register("servo_hold");
    health_start_watchdog();

    uint32_t step = 0U;
    bool started = false;
    bool announced = false;
    bool printed = false;
    uint64_t step_end_us = GET_READY_US;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);
        health_poll(now_us);
        buttons_poll(now_us);
        feedback_poll(now_us);
        servo_poll(now_us);

        bool next = false;
        event_t ev;
        while (events_get(&ev)) {
            if (ev.type != EV_BUTTON_PRESS) {
                continue;
            }
            if (ev.arg == BUTTON_A) {
                next = true;
            } else if (started && (step < POSITION_COUNT)
                       && servo_attached(SERVO_PAN)) {
                servo_detach(SERVO_PAN);
                printf("OFF  head=%+" PRId32 "\n", positions[step]);
            } else {
                /* B before start or after DONE */
            }
        }

        if (!announced && (now_us > 2000000ULL)) {
            announced = true;
            printf("\nBOOT reset=%s boots=%" PRIu32 " watchdog_resets=%" PRIu32
                   "\n", health_reset_name(boot.reason), boot.boots,
                   boot.watchdog_resets);
            printf("SERVO HOLD: %u angles, %u s each. Listen for a hum at"
                   " each one. A = next, B = servo off.\n",
                   (unsigned int)POSITION_COUNT,
                   (unsigned int)(HOLD_US / 1000000ULL));
        }
        if (!announced || (step >= POSITION_COUNT)) {
            continue;
        }
        if (next || (now_us >= step_end_us)) {
            if (started) {
                ++step;
            }
            started = true;
            printed = false;
            if (step >= POSITION_COUNT) {
                servo_set_target(SERVO_PAN, 0);
                puts("DONE");
                continue;
            }
            if (!servo_attached(SERVO_PAN)) {
                servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
                servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
            }
            servo_set_target(SERVO_PAN, positions[step]);
            step_end_us = now_us + HOLD_US;
            feedback_play(TONE_BEEP);
        }
        /* print once it has arrived - the hum only matters while holding */
        if (!printed && !servo_moving(SERVO_PAN)
            && servo_attached(SERVO_PAN)) {
            printed = true;
            step_end_us = now_us + HOLD_US;
            printf("HOLD t_ms=%" PRIu32 " step=%u head=%+" PRId32
                   " side=%s pulse_us=%u\n",
                   (uint32_t)(now_us / 1000U),
                   (unsigned int)(step + 1U), positions[step],
                   side(positions[step]),
                   (unsigned int)servo_pulse(SERVO_PAN));
        }
    }
}
