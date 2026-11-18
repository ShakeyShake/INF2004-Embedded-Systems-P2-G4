/* LOCKINA head scan (radar on the pan head): does the radar's angle for
 * a person follow the head turning?
 *
 * The person sits still in their normal seat. The head holds a series of
 * angles; at each one, after it settles, the radar's angle to the
 * nearest target in the desk zone is recorded for a few seconds.
 *
 * With the radar on the head, a person sitting still should move across
 * the radar's view by the same amount the head turns (slope -1 or +1,
 * which also gives RADAR_TO_PAN_SIGN). A slope near 0 means the radar's
 * angle does not follow the head: tracking cannot converge, whatever the
 * sign (2026-11-18, track_far.log / track_sign.log).
 *
 * Log lines (115200, USB):
 *   SCAN head=<ddeg> n=<samples> bearing=<median ddeg> x=<mm> y=<mm>
 *   RESULT slope_x100=<n> sign_guess=<+1|-1|none>
 * Button A restarts the scan.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "buttons.h"
#include "event_queue.h"
#include "feedback.h"
#include "health.h"
#include "lockina_config.h"
#include "motion.h"
#include "radar.h"
#include "servo.h"
#include "tracker.h"

#define GET_READY_US   10000000ULL
#define SETTLE_US      1500000ULL
#define RECORD_US      4000000ULL
#define MAX_SAMPLES    64U

static const int32_t positions[] = {0, -150, 0, 150, 0, -300, 0, 300, 0};
#define POSITION_COUNT (sizeof(positions) / sizeof(positions[0]))

typedef enum { SCAN_READY, SCAN_MOVE, SCAN_SETTLE, SCAN_RECORD, SCAN_DONE } phase_t;

static int32_t bearings[MAX_SAMPLES];
static int32_t xs[MAX_SAMPLES];
static int32_t ys[MAX_SAMPLES];
static uint32_t count;
static int32_t result_head[POSITION_COUNT];
static int32_t result_bearing[POSITION_COUNT];
static bool result_ok[POSITION_COUNT];

static int32_t median(int32_t *v, uint32_t n)
{
    for (uint32_t i = 1U; i < n; ++i) {
        int32_t key = v[i];
        uint32_t j = i;
        while ((j > 0U) && (v[j - 1U] > key)) {
            v[j] = v[j - 1U];
            --j;
        }
        v[j] = key;
    }
    return (n == 0U) ? 0 : v[n / 2U];
}

static void record(const ld2450_report_t *r)
{
    const ld2450_target_t *best = NULL;
    for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
        const ld2450_target_t *t = &r->targets[i];
        int32_t ax = (t->x_mm < 0) ? -t->x_mm : t->x_mm;
        if (!t->present || (t->y_mm < PRESENCE_MIN_RANGE_MM)
            || (t->y_mm > PRESENCE_MAX_RANGE_MM)
            || (ax > (t->y_mm + PRESENCE_SIDE_MARGIN_MM))) {
            continue;
        }
        if ((best == NULL) || (t->y_mm < best->y_mm)) {
            best = t;
        }
    }
    if ((best != NULL) && (count < MAX_SAMPLES)) {
        bearings[count] = tracker_bearing_ddeg(best->x_mm, best->y_mm);
        xs[count] = best->x_mm;
        ys[count] = best->y_mm;
        ++count;
    }
}

static void print_result(void)
{
    /* Least-squares slope of radar bearing against head angle. */
    int64_t n = 0, sh = 0, sb = 0, shh = 0, shb = 0;
    for (uint32_t i = 0U; i < POSITION_COUNT; ++i) {
        if (!result_ok[i]) {
            continue;
        }
        ++n;
        sh += result_head[i];
        sb += result_bearing[i];
        shh += (int64_t)result_head[i] * result_head[i];
        shb += (int64_t)result_head[i] * result_bearing[i];
    }
    int64_t den = (n * shh) - (sh * sh);
    if ((n < 3) || (den == 0)) {
        puts("RESULT not enough positions with a target");
        return;
    }
    int32_t slope_x100 = (int32_t)(((n * shb) - (sh * sb)) * 100 / den);
    const char *sign = "none";
    if (slope_x100 <= -60) {
        sign = "+1";   /* bearing = world - head: RADAR_TO_PAN_SIGN +1 */
    } else if (slope_x100 >= 60) {
        sign = "-1";
    } else {
        /* the radar angle does not follow the head */
    }
    printf("RESULT slope_x100=%" PRId32 " sign_guess=%s"
           " (expect about -100 or +100; near 0 = angle does not follow"
           " the head)\n", slope_x100, sign);
}

int main(void)
{
    stdio_init_all();
    (void)health_boot();
    events_init();
    buttons_init();
    radar_init();
    feedback_init();
    servo_init();
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
    motion_init();
    motion_set_allowed(true);
    int app_health = health_register("head_scan");
    health_start_watchdog();

    phase_t phase = SCAN_READY;
    uint32_t pos = 0U;
    uint64_t phase_end_us = time_us_64() + GET_READY_US;
    uint64_t next_note_us = 0U;
    bool announced = false;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);
        buttons_poll(now_us);
        radar_poll(now_us);

        event_t ev;
        while (events_get(&ev)) {
            if ((ev.type == EV_BUTTON_PRESS) && (ev.arg == BUTTON_A)) {
                puts("SCAN restart");
                phase = SCAN_READY;
                pos = 0U;
                announced = false;
                phase_end_us = now_us + GET_READY_US;
                (void)motion_track_to(0);
            }
        }

        ld2450_report_t report;
        while (radar_next_report(&report, NULL)) {
            if ((phase == SCAN_RECORD) || (phase == SCAN_DONE)) {
                record(&report);
            }
        }
        /* After the scan the head stays centred: print where the radar
         * sees the nearest person twice a second, so walking sideways
         * shows whether its left/right reading works at all.
         */
        static uint64_t next_watch_us;
        if ((phase == SCAN_DONE) && (now_us >= next_watch_us)) {
            next_watch_us = now_us + 500000ULL;
            if (count > 0U) {
                uint32_t n = count;
                printf("WATCH bearing=%+" PRId32 " x=%" PRId32 " y=%" PRId32
                       "\n", median(bearings, n), median(xs, n),
                       median(ys, n));
            } else {
                puts("WATCH no target in the zone");
            }
            count = 0U;
        }

        switch (phase) {
        case SCAN_READY:
            if (!announced && (now_us > 2000000ULL)) {
                announced = true;
                puts("\nHEAD SCAN: sit still in your normal seat. Starting in"
                     " 10 s; about 1 min. Do not move until RESULT.");
                (void)motion_track_to(0);
            }
            if (announced && (now_us >= phase_end_us)) {
                feedback_play(TONE_OK);
                phase = SCAN_MOVE;
            }
            break;
        case SCAN_MOVE:
            (void)motion_track_to(positions[pos]);
            phase = SCAN_SETTLE;
            phase_end_us = 0U;
            break;
        case SCAN_SETTLE:
            if (servo_moving(SERVO_PAN)) {
                phase_end_us = 0U;
            } else if (phase_end_us == 0U) {
                phase_end_us = now_us + SETTLE_US;
            } else if (now_us >= phase_end_us) {
                radar_reset_stats();   /* drop reports from the move */
                count = 0U;
                phase = SCAN_RECORD;
                phase_end_us = now_us + RECORD_US;
            } else {
                /* settling */
            }
            break;
        case SCAN_RECORD:
            if (now_us >= phase_end_us) {
                uint32_t n = count;
                int32_t b = median(bearings, n);
                int32_t x = median(xs, n);
                int32_t y = median(ys, n);
                result_head[pos] = servo_angle(SERVO_PAN);
                result_bearing[pos] = b;
                result_ok[pos] = (n >= 5U);
                printf("SCAN head=%+" PRId32 " n=%" PRIu32 " bearing=%+" PRId32
                       " x=%" PRId32 " y=%" PRId32 "\n", result_head[pos], n,
                       b, x, y);
                ++pos;
                if (pos < POSITION_COUNT) {
                    phase = SCAN_MOVE;
                } else {
                    print_result();
                    feedback_play(TONE_OK);
                    (void)motion_track_to(0);
                    phase = SCAN_DONE;
                    count = 0U;
                    puts("Done. Button A runs it again. WATCH lines follow:"
                         " walk slowly from your left to your right.");
                }
            }
            break;
        case SCAN_DONE:
        default:
            break;
        }

        if (now_us >= next_note_us) {
            next_note_us = now_us + 1000000ULL;
            if ((phase == SCAN_READY) && announced) {
                printf("starting in %" PRIu32 " s\n",
                       (uint32_t)((phase_end_us - now_us) / 1000000U));
            }
        }

        motion_poll(now_us);
        servo_poll(now_us);
        feedback_poll(now_us);
        health_poll(now_us);
    }
}
