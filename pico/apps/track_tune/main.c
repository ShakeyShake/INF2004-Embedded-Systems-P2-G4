/* LOCKINA tracking tuner (Olivia Lam): guided 9-step test, logged for
 * tools/track_tune.py.
 *
 *   A   record run: head stays centred, raw radar logged. tune offline from this
 *   B   live run: tracking on with the lockina_config.h settings, scored the same way
 *   A during a run aborts it
 *
 * the screen says what to do and how long is left. two beeps = next step.
 * log lines (115200, usb):
 *   C <cfg>          tracker settings used
 *   S t idx name     step starts
 *   R t x y v p x y v p x y v p moving   every radar report
 *   W t n median spread action target heading   every tracker window (live)
 *   E t              run finished
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "feedback.h"
#include "gfx.h"
#include "health.h"
#include "lockina_config.h"
#include "motion.h"
#include "radar.h"
#include "servo.h"
#include "tracker.h"
#include "tracker_config.h"

#define LINES      10U
#define LINE_CHARS 40U

typedef struct {
    const char *name;     /* track_tune.py keys its scoring off this */
    const char *line1;
    const char *line2;
    uint32_t seconds;
} step_t;

/* kept short - a 4.5 min run was too long to sit through properly */
static const step_t steps[] = {
    {"still", "Sit centred.", "Read or look at the desk.", 20U},
    {"typing", "Type or write", "normally.", 20U},
    {"fidget", "Lean back, stretch,", "look around. Stay seated.", 20U},
    {"small_shift", "Shift chair ~10 cm", "to YOUR left. Stay.", 15U},
    {"shift_left", "Move chair ~30 cm", "to YOUR left. Sit still.", 15U},
    {"shift_right", "Move ~30 cm to YOUR", "right of centre. Still.", 20U},
    {"back_centre", "Move back to centre.", "Sit still.", 15U},
    {"walk_away", "Step sideways out of", "view. No need to leave.", 10U},
    {"return", "Come back and sit", "centred.", 15U},
};
#define STEP_COUNT (sizeof(steps) / sizeof(steps[0]))

typedef enum {
    RUN_IDLE = 0,
    RUN_GET_READY,
    RUN_STEP,
    RUN_DONE
} run_state_t;

static char text[LINES][LINE_CHARS];
static uint16_t colour[LINES];

static run_state_t state = RUN_IDLE;
static bool live = false;
static uint32_t step_idx;
static uint64_t step_end_us;
static uint32_t moves;
static tracker_t trk;

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    (void)ctx;
    gfx_strip_t strip = {pixels, y0, rows};
    gfx_fill(&strip, GFX_BLACK);
    for (unsigned int i = 0U; i < LINES; ++i) {
        int scale = (i == 1U) ? 2 : 1;
        (void)gfx_text(&strip, 6, (int)(8U + (i * 22U)), text[i], colour[i], scale);
    }
}

static void line(unsigned int i, uint16_t c, const char *s)
{
    (void)snprintf(text[i], LINE_CHARS, "%s", s);
    colour[i] = c;
}

static void show(uint64_t now_us)
{
    char buf[LINE_CHARS];
    memset(text, 0, sizeof text);

    line(0U, GFX_GREY, live ? "LIVE run (tracking on)" : "RECORD run (head still)");
    if (state == RUN_IDLE) {
        line(0U, GFX_GREY, "LOCKINA tracking tuner");
        line(1U, GFX_WHITE, "Ready");
        line(3U, GFX_YELLOW, "A: record run");
        line(4U, GFX_YELLOW, "   head stays still");
        line(5U, GFX_CYAN, "B: live run");
        line(6U, GFX_CYAN, "   tracking on");
        line(8U, GFX_GREY, "open the serial log first");
    } else if (state == RUN_GET_READY) {
        line(1U, GFX_WHITE, "Get ready");
        (void)snprintf(buf, sizeof buf, "starts in %" PRIu32 " s",
                       (uint32_t)((step_end_us - now_us) / 1000000U) + 1U);
        line(3U, GFX_YELLOW, buf);
        line(4U, GFX_GREY, "sit centred, ~60-80 cm away");
    } else if (state == RUN_STEP) {
        const step_t *st = &steps[step_idx];
        (void)snprintf(buf, sizeof buf, "%" PRIu32 "/%u %s", step_idx + 1U,
                       (unsigned int)STEP_COUNT, st->name);
        line(1U, GFX_WHITE, buf);
        line(3U, GFX_YELLOW, st->line1);
        line(4U, GFX_YELLOW, st->line2);
        uint32_t left = (uint32_t)((step_end_us - now_us) / 1000000U) + 1U;
        (void)snprintf(buf, sizeof buf, "%" PRIu32 " s left", left);
        line(6U, GFX_GREEN, buf);
        /* heads-up so the next move isn't a scramble after the beep */
        if ((left <= 5U) && ((step_idx + 1U) < STEP_COUNT)) {
            (void)snprintf(buf, sizeof buf, "next: %s", steps[step_idx + 1U].line1);
            line(7U, GFX_CYAN, buf);
        }
    } else {
        line(1U, GFX_WHITE, "Done");
        line(3U, GFX_YELLOW, "save the serial log,");
        line(4U, GFX_YELLOW, "then run track_tune.py");
        line(6U, GFX_GREY, "A: record  B: live");
    }
    radar_stats_t rs = radar_stats();
    uint32_t fps = rs.fps;
    if (fps == 0U) {
        /* bytes tells power/wiring apart from garbled data - no serial needed to triage */
        line(7U, GFX_RED, "RADAR: NO DATA");
        (void)snprintf(buf, sizeof buf, "bytes %" PRIu32 " frames %" PRIu32
                       " bad %" PRIu32, rs.bytes, rs.frames, rs.bad_frames);
        line(8U, GFX_RED, buf);
    } else {
        (void)snprintf(buf, sizeof buf, "radar %" PRIu32 " fps  x %" PRId32
                       " y %" PRId32, fps, trk.last_x_mm, trk.last_y_mm);
        line(8U, GFX_GREEN, buf);
    }
    (void)snprintf(buf, sizeof buf, "head %" PRId32 " ddeg  moves %" PRIu32,
                   motion_heading(), moves);
    line(9U, GFX_GREY, buf);
    display_invalidate(DISPLAY_ALL_STRIPS);
}

static void print_cfg(void)
{
    const tracker_cfg_t *c = &trk.cfg;
    printf("C mode=%s deadband=%" PRId32 " confirm=%" PRIu32 " period=%" PRIu32
           " min_samples=%" PRIu32 " settle=%" PRIu32 " fast=%" PRId32
           " spread=%" PRId32 " gate=%" PRId32 " lock=%" PRIu32 " sign=%" PRId32
           " follow=%" PRId32 " follow_ms=%" PRIu32
           " deadband_mm=%" PRId32 " deadband_min=%" PRId32
           " offset=%" PRId32 " limit=%" PRId32 " min_mm=%" PRId32
           " max_mm=%" PRId32 " speed_min=%" PRId32 " return=%" PRIu32
           " return_on=%d deg_s=%d on_head=%d arm=%" PRIu32
           " arm_reports=%" PRIu32 "\n",
           live ? "live" : "record", c->deadband_ddeg, c->confirm_windows,
           c->period_us / 1000U, c->min_samples, c->settle_us / 1000U,
           c->fast_offset_ddeg, c->max_spread_ddeg, c->gate_ddeg,
           c->lock_us / 1000U, c->radar_sign, c->follow_up_ddeg,
           c->follow_up_us / 1000U, c->deadband_mm, c->deadband_min_ddeg,
           c->radar_offset_ddeg,
           c->limit_ddeg, c->min_range_mm, c->max_range_mm, c->speed_min_cm_s,
           c->return_us / 1000U, c->return_enabled ? 1 : 0, SERVO_MAX_DEG_PER_S,
           c->radar_on_head ? 1 : 0, c->motion_arm_us / 1000U,
           c->motion_min_reports);
}

static void start_run(bool live_run, uint64_t now_us)
{
    /* a run with a dead radar is minutes of nothing - refuse up front */
    if (radar_stats().fps == 0U) {
        printf("X no radar data - check the radar cable and power, then press again\n");
        feedback_play(TONE_ERROR);
        return;
    }
    live = live_run;
    moves = 0U;
    tracker_cfg_t cfg = lockina_tracker_cfg();
    tracker_init(&trk, &cfg, now_us);
    (void)motion_track_to(0);
    print_cfg();
    state = RUN_GET_READY;
    step_end_us = now_us + 5000000ULL;
    feedback_play(TONE_STARTUP);
}

static void next_step(uint64_t now_us)
{
    if (state == RUN_GET_READY) {
        step_idx = 0U;
    } else {
        ++step_idx;
    }
    if (step_idx >= STEP_COUNT) {
        state = RUN_DONE;
        printf("E %" PRIu32 "\n", (uint32_t)(now_us / 1000U));
        feedback_play(TONE_OK);
        return;
    }
    state = RUN_STEP;
    step_end_us = now_us + ((uint64_t)steps[step_idx].seconds * 1000000ULL);
    printf("S %" PRIu32 " %" PRIu32 " %s\n", (uint32_t)(now_us / 1000U), step_idx,
           steps[step_idx].name);
    feedback_play(TONE_OK);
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

    tracker_cfg_t cfg = lockina_tracker_cfg();
    tracker_init(&trk, &cfg, time_us_64());

    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, NULL);
    int app_health = health_register("track_tune");
    health_start_watchdog();
    feedback_leds(0U, 0U, 60U);

    uint64_t next_screen_us = 0U;
    uint64_t radar_dead_since_us = 0U;
    uint64_t last_window_us = trk.window_start_us;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);
        buttons_poll(now_us);
        radar_poll(now_us);

        event_t ev;
        while (events_get(&ev)) {
            if (ev.type != EV_BUTTON_PRESS) {
                continue;
            }
            bool running = (state == RUN_GET_READY) || (state == RUN_STEP);
            if (running && (ev.arg == BUTTON_A)) {
                printf("E %" PRIu32 " aborted\n", (uint32_t)(now_us / 1000U));
                state = RUN_IDLE;
                (void)motion_track_to(0);
            } else if (!running) {
                start_run(ev.arg == BUTTON_B, now_us);
            } else {
                /* barr-c wants the final else */
            }
            next_screen_us = 0U;
        }

        bool running = (state == RUN_GET_READY) || (state == RUN_STEP);
        /* radar dropped out mid-run - the rest of the log would be empty, stop now */
        if (running && (radar_stats().fps == 0U)) {
            if (radar_dead_since_us == 0U) {
                radar_dead_since_us = now_us;
            } else if ((now_us - radar_dead_since_us) > 3000000ULL) {
                printf("E %" PRIu32 " aborted no_radar\n", (uint32_t)(now_us / 1000U));
                state = RUN_IDLE;
                feedback_play(TONE_ERROR);
                next_screen_us = 0U;
            } else {
                /* barr-c wants the final else */
            }
        } else {
            radar_dead_since_us = 0U;
        }
        running = (state == RUN_GET_READY) || (state == RUN_STEP);
        if (running && (now_us >= step_end_us)) {
            next_step(now_us);
            next_screen_us = 0U;
        }

        bool moving = servo_moving(SERVO_PAN);
        if (moving) {
            tracker_note_motion(&trk, now_us);
        }
        ld2450_report_t report;
        tracker_set_head(&trk, servo_angle(SERVO_PAN));
        while (radar_next_report(&report, NULL)) {
            tracker_feed(&trk, &report, moving, now_us);
            if (state == RUN_STEP) {
                const ld2450_target_t *t = report.targets;
                /* last field = head angle: on-head radar data is relative to it */
                printf("R %" PRIu32 " %d %d %d %d %d %d %d %d %d %d %d %d %d"
                       " %" PRId32 "\n",
                       (uint32_t)(now_us / 1000U),
                       t[0].x_mm, t[0].y_mm, t[0].speed_cm_s, t[0].present ? 1 : 0,
                       t[1].x_mm, t[1].y_mm, t[1].speed_cm_s, t[1].present ? 1 : 0,
                       t[2].x_mm, t[2].y_mm, t[2].speed_cm_s, t[2].present ? 1 : 0,
                       moving ? 1 : 0, servo_angle(SERVO_PAN));
            }
        }

        if (live && (state == RUN_STEP)) {
            int32_t target = 0;
            tracker_action_t action = tracker_decide(&trk, motion_heading(),
                                                     &target, now_us);
            if (action != TRACK_HOLD) {
                (void)motion_track_to(target);
                ++moves;
            }
            if (trk.window_start_us != last_window_us) {
                last_window_us = trk.window_start_us;
                printf("W %" PRIu32 " %" PRIu32 " %" PRId32 " %" PRId32
                       " %d %" PRId32 " %" PRId32 "\n", (uint32_t)(now_us / 1000U),
                       trk.last_count, trk.last_median_ddeg,
                       trk.last_spread_ddeg, (int)action,
                       (action != TRACK_HOLD) ? target : 0, motion_heading());
            }
        } else if (!running) {
            /* keep the window from going stale between runs */
            tracker_reset_window(&trk, now_us);
        } else {
            /* record run: decide nothing, head stays put */
        }

        if (now_us >= next_screen_us) {
            next_screen_us = now_us + 1000000U;
            show(now_us);
        }

        motion_poll(now_us);
        servo_poll(now_us);
        feedback_poll(now_us);
        display_poll(now_us);
        health_poll(now_us);
    }
}
