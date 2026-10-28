/* Pairwise self-tests P1-P8: two parts running at once. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "display.h"
#include "feedback.h"
#include "gesture.h"
#include "gfx.h"
#include "health.h"
#include "link.h"
#include "lockina_config.h"
#include "radar.h"
#include "selftest.h"
#include "servo.h"
#include "touch.h"

static int32_t abs_i32(int32_t value)
{
    return (value < 0) ? -value : value;
}

/* Confirmation step shared by the tests that move the servos. */
static bool servo_ready_or_fail(const char *id)
{
    if (!st_session.pan_known) {
        st_result(id, "FAIL", "reason=pan_servo_not_identified (run s7 or "
                  "set SERVO_PINS_CONFIRMED)");
        return false;
    }
    return true;
}

/* ======================================================================
 * P1 Servo + radar: what the radar reports while the gimbal moves.
 * ==================================================================== */

#define P1_MOVES      20U
#define P1_SWING_DDEG 150
#define P1_STILL_MS   1500U
#define P1_JUMP_MM    300

enum { PH_MOVING = 0, PH_SETTLING, PH_STILL, PH_COUNT };
static const char *const phase_names[PH_COUNT] = {"moving", "settling",
                                                  "still"};

static struct {
    enum { P1_CONFIRM, P1_RUN, P1_DONE } state;
    unsigned int moves;
    bool moving;
    uint64_t stopped_us;
    uint64_t next_move_us;
    ld2450_report_t prev;
    bool have_prev;
    uint32_t reports[PH_COUNT];
    uint32_t appear[PH_COUNT];
    uint32_t jump[PH_COUNT];
    radar_stats_t base;
} p1;

static void p1_start(uint64_t now)
{
    (void)now;
    memset(&p1, 0, sizeof(p1));
    if (!servo_ready_or_fail("P1")) {
        p1.state = P1_DONE;
        return;
    }
    st_text(0U, "P1 servo + radar");
    st_log("20 pan moves of +/-15 deg at %d deg/s, 1.5 s still between, "
           "radar logged throughout.", SERVO_MAX_DEG_PER_S);
    st_ask("Power from the power bank or a 5 V 2 A supply, not laptop USB. "
           "Sit still in front of the radar. Type y to start.");
    p1.state = P1_CONFIRM;
}

static void p1_line(const char *line, uint64_t now)
{
    if (p1.state != P1_CONFIRM) {
        return;
    }
    if (!st_line_is(line, "y")) {
        st_result("P1", "FAIL", "reason=cancelled_by_user");
        p1.state = P1_DONE;
        return;
    }
    st_attach_servos();
    servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    p1.base = radar_stats();
    st_drain_radar();
    p1.next_move_us = now + 1000000U;
    p1.stopped_us = now;
    p1.state = P1_RUN;
}

static void p1_score(const ld2450_report_t *report, unsigned int phase)
{
    ++p1.reports[phase];
    if (!p1.have_prev) {
        p1.prev = *report;
        p1.have_prev = true;
        return;
    }
    for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
        const ld2450_target_t *now_t = &report->targets[i];
        const ld2450_target_t *was_t = &p1.prev.targets[i];
        if (now_t->present && !was_t->present) {
            ++p1.appear[phase];
        } else if (now_t->present && was_t->present) {
            int32_t moved = abs_i32((int32_t)now_t->x_mm - was_t->x_mm)
                + abs_i32((int32_t)now_t->y_mm - was_t->y_mm);
            if (moved > P1_JUMP_MM) {
                ++p1.jump[phase];
            }
        }
    }
    p1.prev = *report;
}

static bool p1_step(uint64_t now)
{
    if (p1.state == P1_DONE) {
        return true;
    }
    if (p1.state == P1_CONFIRM) {
        st_drain_radar();
        return false;
    }
    bool moving = servo_moving(SERVO_PAN);
    if (p1.moving && !moving) {
        p1.stopped_us = now;
        p1.next_move_us = now + (P1_STILL_MS * 1000ULL);
    }
    p1.moving = moving;

    ld2450_report_t report;
    while (radar_next_report(&report, NULL)) {
        unsigned int phase = moving ? PH_MOVING
            : (st_ms(p1.stopped_us, now) < SETTLE_MS) ? PH_SETTLING
                                                       : PH_STILL;
        p1_score(&report, phase);
    }
    if (!moving && (now >= p1.next_move_us)) {
        if (p1.moves >= P1_MOVES) {
            uint32_t ev_all = 0U;
            uint32_t rep_all = 0U;
            for (unsigned int ph = 0U; ph < PH_COUNT; ++ph) {
                st_log("P1 %-8s reports=%" PRIu32 " appear=%" PRIu32
                       " jump=%" PRIu32, phase_names[ph], p1.reports[ph],
                       p1.appear[ph], p1.jump[ph]);
                ev_all += p1.appear[ph] + p1.jump[ph];
                rep_all += p1.reports[ph];
            }
            uint32_t ev_still = p1.appear[PH_STILL] + p1.jump[PH_STILL];
            radar_stats_t r = radar_stats();
            /* Events per 100 reports, without and with blanking. */
            st_result("P1", "MEASURED",
                      "moves=%u events_per100_no_blanking=%" PRIu32
                      " events_per100_with_blanking=%" PRIu32
                      " moving_events=%" PRIu32 " settling_events=%" PRIu32
                      " still_events=%" PRIu32 " overflow=%" PRIu32
                      " bad_frames=%" PRIu32 " resets=0", p1.moves,
                      (rep_all != 0U) ? (100U * ev_all) / rep_all : 0U,
                      (p1.reports[PH_STILL] != 0U)
                          ? (100U * ev_still) / p1.reports[PH_STILL] : 0U,
                      p1.appear[PH_MOVING] + p1.jump[PH_MOVING],
                      p1.appear[PH_SETTLING] + p1.jump[PH_SETTLING],
                      ev_still, r.overflow_bytes - p1.base.overflow_bytes,
                      r.bad_frames - p1.base.bad_frames);
            st_centre_servos();
            p1.state = P1_DONE;
            return false;
        }
        int32_t target = ((p1.moves % 2U) == 0U) ? P1_SWING_DDEG
                                                  : -P1_SWING_DDEG;
        servo_set_target(SERVO_PAN, target);
        ++p1.moves;
        st_text(1U, "move %u/%u", p1.moves, P1_MOVES);
        p1.next_move_us = UINT64_MAX;
    }
    return false;
}

static void p1_stop(void)
{
    st_centre_servos();
}

const st_test_t st_p1 = {"P1", "Servo + radar: 20 pan moves (moves!)", true,
                         p1_start, p1_step, NULL, p1_line, p1_stop};

/* ======================================================================
 * P2 Display + radar: continuous full redraws while the radar streams.
 * ==================================================================== */

static struct {
    uint64_t start_us;
    uint32_t frames_base;
    radar_stats_t base;
} p2;

static void p2_start(uint64_t now)
{
    p2.start_us = now;
    p2.base = radar_stats();
    display_reset_stats();
    p2.frames_base = st_frames_drawn();
    st_screen(ST_SCREEN_ANIM, 0U);
    st_log("P2 redrawing the full screen continuously for 10 s.");
}

static bool p2_step(uint64_t now)
{
    if (st_ms(p2.start_us, now) < 10000U) {
        return false;
    }
    radar_stats_t r = radar_stats();
    display_stats_t d = display_stats();
    uint32_t frames = st_frames_drawn() - p2.frames_base;
    uint32_t ovf = r.overflow_bytes - p2.base.overflow_bytes;
    uint32_t bad = r.bad_frames - p2.base.bad_frames;
    uint32_t radar_frames = r.frames - p2.base.frames;
    bool pass = (ovf == 0U) && (bad == 0U) && (radar_frames >= 50U);
    st_result("P2", pass ? "PASS" : "FAIL",
              "display_frames=%" PRIu32 " display_fps_x10=%" PRIu32
              " max_frame_us=%" PRIu32 " max_display_poll_us=%" PRIu32
              " radar_frames=%" PRIu32 " overflow=%" PRIu32 " bad_frames=%"
              PRIu32 " loop_max_us=%" PRIu32, frames, frames,
              d.max_frame_us, d.max_poll_us, radar_frames, ovf, bad,
              health_stats().loop_max_us);
    return true;
}

const st_test_t st_p2 = {"P2", "Display + radar: 10 s of full redraws",
                         false, p2_start, p2_step, NULL, NULL, NULL};

/* ======================================================================
 * P3 / P5 Touch -> visible feedback latency.
 * GP1 goes high in the touch ISR and low once the feedback strip has
 * been sent, so a logic analyser can confirm the software times.
 * ==================================================================== */

#define LAT_TRIALS 30U

typedef struct {
    const char *id;
    unsigned int phase;        /* 0 = idle screen, 1 = animation */
    unsigned int phases;
    unsigned int trials;
    unsigned int target_trials;
    bool waiting_strip;
    uint64_t edge_us;
    uint64_t request_us;
    uint32_t max_ms[2];
    uint32_t sum_ms[2];
    uint32_t count[2];
    uint32_t max_debounce_ms;
    uint64_t phase_end_us;
    bool done;
    bool colour_on;
} latency_t;

static latency_t lat;

static void lat_begin_phase(uint64_t now)
{
    lat.trials = 0U;
    lat.phase_end_us = now + 120000000U;
    if (lat.phase == 0U) {
        st_screen(ST_SCREEN_TEXT, 0U);
        st_text(0U, "%s touch latency", lat.id);
        st_text(1U, "idle screen");
    } else {
        st_screen(ST_SCREEN_ANIM, 0U);
    }
    st_action("%s %s: tap the touch sensor %u times, about 1 s apart "
              "(type 'n' to finish this part early).", lat.id,
              (lat.phase == 0U) ? "idle screen" : "during animation",
              lat.target_trials);
}

static void lat_start(const char *id, unsigned int phases,
                      unsigned int trials, uint64_t now)
{
    memset(&lat, 0, sizeof(lat));
    lat.id = id;
    lat.phases = phases;
    lat.target_trials = trials;
    touch_set_marker((int)MARKER_A_PIN);
    lat_begin_phase(now);
}

static void lat_event(const event_t *event, uint64_t now)
{
    if ((event->type != EV_TOUCH_PRESS) || lat.waiting_strip) {
        return;
    }
    lat.edge_us = event->t_us;
    lat.request_us = now;
    uint32_t debounce_ms = st_ms(event->t_us, now);
    if (debounce_ms > lat.max_debounce_ms) {
        lat.max_debounce_ms = debounce_ms;
    }
    lat.colour_on = !lat.colour_on;
    st_feedback(lat.colour_on ? GFX_GREEN : GFX_RED);
    lat.waiting_strip = true;
}

static void lat_finish_phase(uint64_t now)
{
    unsigned int ph = lat.phase;
    st_log("%s phase %s: trials=%" PRIu32 " max_ms=%" PRIu32 " avg_ms=%"
           PRIu32, lat.id, (ph == 0U) ? "idle" : "animation", lat.count[ph],
           lat.max_ms[ph],
           (lat.count[ph] != 0U) ? lat.sum_ms[ph] / lat.count[ph] : 0U);
    if (++lat.phase < lat.phases) {
        lat_begin_phase(now);
    } else {
        lat.done = true;
    }
}

static void lat_step(uint64_t now)
{
    if (lat.waiting_strip
        && (st_strip_sent_us(ST_FEEDBACK_STRIP) > lat.request_us)) {
        uint64_t sent = st_strip_sent_us(ST_FEEDBACK_STRIP);
        gpio_put(MARKER_A_PIN, false);
        uint32_t ms = st_ms(lat.edge_us, sent);
        uint32_t us = (uint32_t)(sent - lat.edge_us);
        unsigned int ph = lat.phase;
        ++lat.count[ph];
        lat.sum_ms[ph] += ms;
        if (ms > lat.max_ms[ph]) {
            lat.max_ms[ph] = ms;
        }
        ++lat.trials;
        st_log("%s trial %u (%s) touch_to_visible_us=%" PRIu32, lat.id,
               lat.trials, (ph == 0U) ? "idle" : "anim", us);
        lat.waiting_strip = false;
        if (lat.trials >= lat.target_trials) {
            lat_finish_phase(now);
        }
    }
    if (!lat.done && (now >= lat.phase_end_us)) {
        lat_finish_phase(now);
    }
}

static void lat_line(const char *line, uint64_t now)
{
    if (st_line_is(line, "n") && !lat.done) {
        lat_finish_phase(now);
    }
}

static void lat_stop(void)
{
    touch_set_marker(-1);
    gesture_set_period_ms(GESTURE_POLL_MS);
}

/* P3: idle and animated, 30 trials each. */
static void p3_start(uint64_t now)
{
    lat_start("P3", 2U, LAT_TRIALS, now);
}

static bool p3_step(uint64_t now)
{
    lat_step(now);
    if (!lat.done) {
        return false;
    }
    uint32_t worst = (lat.max_ms[0] > lat.max_ms[1]) ? lat.max_ms[0]
                                                      : lat.max_ms[1];
    bool pass = (lat.count[0] > 0U) && (lat.count[1] > 0U) && (worst <= 200U);
    st_result("P3", pass ? "PASS" : "FAIL",
              "idle_trials=%" PRIu32 " idle_max_ms=%" PRIu32 " idle_avg_ms=%"
              PRIu32 " anim_trials=%" PRIu32 " anim_max_ms=%" PRIu32
              " anim_avg_ms=%" PRIu32 " max_edge_to_event_ms=%" PRIu32
              " target_ms=200", lat.count[0], lat.max_ms[0],
              (lat.count[0] != 0U) ? lat.sum_ms[0] / lat.count[0] : 0U,
              lat.count[1], lat.max_ms[1],
              (lat.count[1] != 0U) ? lat.sum_ms[1] / lat.count[1] : 0U,
              lat.max_debounce_ms);
    return true;
}

const st_test_t st_p3 = {"P3", "Touch + display: latency, 30 idle + 30 anim",
                         false, p3_start, p3_step, lat_event, lat_line,
                         lat_stop};

/* P5: touch latency while the gesture sensor is polled every 10 ms. */
static uint32_t p5_gesture_base;

static void p5_start(uint64_t now)
{
    gesture_set_period_ms(10U);
    p5_gesture_base = gesture_stats().polls;
    lat_start("P5", 1U, 15U, now);
    st_log("P5 gesture polling every 10 ms (normally %u ms).",
           GESTURE_POLL_MS);
}

static bool p5_step(uint64_t now)
{
    lat_step(now);
    if (!lat.done) {
        return false;
    }
    gesture_stats_t g = gesture_stats();
    bool pass = (lat.count[0] > 0U) && (lat.max_ms[0] <= 200U);
    st_result("P5", pass ? "PASS" : "FAIL",
              "trials=%" PRIu32 " max_ms=%" PRIu32 " avg_ms=%" PRIu32
              " gesture_polls=%" PRIu32 " gesture_max_poll_us=%" PRIu32
              " i2c_errors=%" PRIu32 " loop_max_us=%" PRIu32, lat.count[0],
              lat.max_ms[0],
              (lat.count[0] != 0U) ? lat.sum_ms[0] / lat.count[0] : 0U,
              g.polls - p5_gesture_base, g.max_poll_us, g.i2c_errors,
              health_stats().loop_max_us);
    gesture_set_period_ms(GESTURE_POLL_MS);
    return true;
}

const st_test_t st_p5 = {"P5", "Gesture + touch: latency with fast I2C polls",
                         false, p5_start, p5_step, lat_event, lat_line,
                         lat_stop};

/* ======================================================================
 * P4 Radar + link: both UARTs busy for 60 s.
 * ==================================================================== */

static struct {
    uint64_t start_us;
    uint64_t next_send_us;
    uint32_t sent;
    uint32_t send_refused;
    uint32_t acks;
    radar_stats_t radar_base;
    link_stats_t link_base;
} p4;

static void p4_start(uint64_t now)
{
    memset(&p4, 0, sizeof(p4));
    p4.start_us = now;
    p4.next_send_us = now;
    p4.radar_base = radar_stats();
    p4.link_base = link_stats();
    st_text(0U, "P4 radar + link");
    st_log("P4 60 s: radar streaming, MOTION stop sent every 100 ms, link "
           "is %s.", link_up() ? "UP" : "down");
}

static void p4_event(const event_t *event, uint64_t now)
{
    (void)now;
    if (event->type == EV_MOTION_ACKED) {
        ++p4.acks;
    } else if ((event->type == EV_LINK_UP) || (event->type == EV_LINK_DOWN)) {
        st_log("EVENT %s", event_name(event->type));
    }
}

static bool p4_step(uint64_t now)
{
    if (now >= p4.next_send_us) {
        p4.next_send_us = now + 100000U;
        if (link_send_motion(false)) {
            ++p4.sent;
        } else {
            ++p4.send_refused;
        }
    }
    if (st_ms(p4.start_us, now) < 60000U) {
        return false;
    }
    radar_stats_t r = radar_stats();
    link_stats_t l = link_stats();
    uint32_t hb = l.ll.heartbeats_rx - p4.link_base.ll.heartbeats_rx;
    uint32_t missed = (hb >= 59U) ? 0U : 59U - hb;
    uint32_t ovf = r.overflow_bytes - p4.radar_base.overflow_bytes;
    uint32_t bad = r.bad_frames - p4.radar_base.bad_frames;
    uint32_t crc = l.bad_crc - p4.link_base.bad_crc;
    uint32_t gave_up = l.ll.gave_up - p4.link_base.ll.gave_up;
    bool pass = (ovf == 0U) && (bad == 0U) && (crc == 0U) && (missed == 0U)
        && (gave_up == 0U) && (p4.acks == p4.sent);
    st_result("P4", pass ? "PASS" : "FAIL",
              "radar_frames=%" PRIu32 " radar_overflow=%" PRIu32
              " radar_bad=%" PRIu32 " link_crc_errors=%" PRIu32
              " heartbeats_rx=%" PRIu32 " missed_heartbeats=%" PRIu32
              " sent=%" PRIu32 " acks=%" PRIu32 " refused=%" PRIu32
              " gave_up=%" PRIu32 " retries=%" PRIu32 " link_rx_overflow=%"
              PRIu32, r.frames - p4.radar_base.frames, ovf, bad, crc, hb,
              missed, p4.sent, p4.acks, p4.send_refused, gave_up,
              l.ll.retries - p4.link_base.ll.retries,
              l.rx_overflow - p4.link_base.rx_overflow);
    return true;
}

const st_test_t st_p4 = {"P4", "Radar + link: both UARTs busy for 60 s",
                         false, p4_start, p4_step, p4_event, NULL, NULL};

/* ======================================================================
 * P6 Touch -> camera: touch to CAPTURE_DONE, 10 trials.
 * ==================================================================== */

#define P6_TRIALS 10U

static struct {
    unsigned int trials;
    unsigned int ok;
    unsigned int failed;
    uint8_t req;
    bool waiting;
    uint64_t edge_us;
    uint64_t deadline_us;
    uint64_t end_us;
    uint32_t max_ms;
    uint32_t sum_ms;
    uint32_t retries_base;
} p6;

static void p6_start(uint64_t now)
{
    memset(&p6, 0, sizeof(p6));
    p6.end_us = now + 180000000U;
    p6.retries_base = link_stats().ll.retries;
    st_text(0U, "P6 touch -> camera");
    st_action("Tap the touch sensor %u times. Wait for the beep after each "
              "photo before tapping again (link is %s).", P6_TRIALS,
              link_up() ? "UP" : "down");
}

static void p6_trial_done(bool ok, uint64_t now, int32_t status,
                          int32_t bytes)
{
    uint32_t ms = st_ms(p6.edge_us, now);
    ++p6.trials;
    if (ok) {
        ++p6.ok;
        p6.sum_ms += ms;
        if (ms > p6.max_ms) {
            p6.max_ms = ms;
        }
        feedback_play(TONE_OK);
    } else {
        ++p6.failed;
        feedback_play(TONE_ERROR);
    }
    st_log("P6 trial %u req=%u %s status=%" PRId32 " jpeg_bytes=%" PRId32
           " touch_to_done_ms=%" PRIu32, p6.trials, p6.req,
           ok ? "DONE" : "FAILED", status, bytes, ms);
    st_text(1U, "%u/%u ok %u", p6.trials, P6_TRIALS, p6.ok);
    p6.waiting = false;
}

static void p6_event(const event_t *event, uint64_t now)
{
    if ((event->type == EV_TOUCH_PRESS) && !p6.waiting) {
        p6.edge_us = event->t_us;
        p6.req = link_request_capture();
        if (p6.req == 0U) {
            p6_trial_done(false, now, -1, 0);
            return;
        }
        feedback_play(TONE_BEEP);
        p6.waiting = true;
        p6.deadline_us = now + (CAPTURE_TIMEOUT_MS * 1000ULL);
    } else if ((event->type == EV_CAPTURE_DONE) && p6.waiting
               && (event->arg == p6.req)) {
        p6_trial_done(event->v1 == 0, now, event->v1, event->v2);
    } else if ((event->type == EV_CAPTURE_FAILED) && p6.waiting
               && (event->arg == p6.req)) {
        p6_trial_done(false, now, -2, 0);
    }
}

static bool p6_step(uint64_t now)
{
    if (p6.waiting && (now >= p6.deadline_us)) {
        p6_trial_done(false, now, -3, 0);
    }
    if ((p6.trials < P6_TRIALS) && (now < p6.end_us)) {
        return false;
    }
    bool pass = (p6.ok == P6_TRIALS);
    st_result("P6", pass ? "PASS" : "FAIL",
              "trials=%u ok=%u failed=%u max_ms=%" PRIu32 " avg_ms=%" PRIu32
              " link_retries=%" PRIu32, p6.trials, p6.ok, p6.failed,
              p6.max_ms, (p6.ok != 0U) ? p6.sum_ms / p6.ok : 0U,
              link_stats().ll.retries - p6.retries_base);
    return true;
}

const st_test_t st_p6 = {"P6", "Touch -> camera: 10 captures end to end",
                         false, p6_start, p6_step, p6_event, NULL, NULL};

/* ======================================================================
 * P7 Flash + radar (X1-lite): erase and program the LAST 4 KB sector
 * only, timed, while the radar streams.
 * ==================================================================== */

extern char __flash_binary_end;

#define P7_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)

static struct {
    enum { P7_BEFORE, P7_AFTER, P7_DONE } phase;
    uint64_t phase_end_us;
    uint32_t frames_before;
    uint32_t frames_after;
    uint32_t erase_us;
    uint32_t program_us;
    bool verify_ok;
    bool overrun;
    radar_stats_t base;
    radar_stats_t mid;
} p7;

static void p7_start(uint64_t now)
{
    memset(&p7, 0, sizeof(p7));
    uint32_t binary_end = (uint32_t)(uintptr_t)&__flash_binary_end - XIP_BASE;
    st_text(0U, "P7 flash + radar");
    st_log("P7 sector offset 0x%06X (flash %u KB), program ends at 0x%06"
           PRIX32, (unsigned int)P7_OFFSET,
           (unsigned int)(PICO_FLASH_SIZE_BYTES / 1024U), binary_end);
    if (binary_end > P7_OFFSET) {
        st_result("P7", "FAIL", "reason=program_overlaps_last_sector");
        p7.phase = P7_DONE;
        return;
    }
    p7.base = radar_stats();
    p7.phase = P7_BEFORE;
    p7.phase_end_us = now + 2000000U;
}

static void p7_flash_ops(void)
{
    static uint8_t page[FLASH_PAGE_SIZE];
    for (unsigned int i = 0U; i < FLASH_PAGE_SIZE; ++i) {
        page[i] = (uint8_t)(i ^ 0x5AU);
    }
    /* Clear a stale overrun flag so we only see this operation's. */
    uart_get_hw(uart1)->rsr = 0U;
    /* Interrupts off for the whole operation: radar bytes that arrive
     * while the 32-byte UART FIFO is full are lost. That is what we
     * are measuring.
     */
    uint32_t saved = save_and_disable_interrupts();
    uint64_t t0 = time_us_64();
    flash_range_erase(P7_OFFSET, FLASH_SECTOR_SIZE);
    uint64_t t1 = time_us_64();
    flash_range_program(P7_OFFSET, page, FLASH_PAGE_SIZE);
    uint64_t t2 = time_us_64();
    restore_interrupts(saved);
    p7.erase_us = (uint32_t)(t1 - t0);
    p7.program_us = (uint32_t)(t2 - t1);
    p7.overrun = (uart_get_hw(uart1)->rsr & UART_UARTRSR_OE_BITS) != 0U;
    const uint8_t *stored = (const uint8_t *)(XIP_BASE + P7_OFFSET);
    p7.verify_ok = (memcmp(stored, page, FLASH_PAGE_SIZE) == 0);
}

static bool p7_step(uint64_t now)
{
    if (p7.phase == P7_DONE) {
        return true;
    }
    if (now < p7.phase_end_us) {
        return false;
    }
    if (p7.phase == P7_BEFORE) {
        p7.mid = radar_stats();
        p7.frames_before = p7.mid.frames - p7.base.frames;
        p7_flash_ops();
        p7.phase = P7_AFTER;
        p7.phase_end_us = time_us_64() + 2000000U;
        return false;
    }
    radar_stats_t r = radar_stats();
    p7.frames_after = r.frames - p7.mid.frames;
    uint32_t lost = (p7.frames_before > p7.frames_after)
        ? p7.frames_before - p7.frames_after : 0U;
    st_result("P7", p7.verify_ok ? "MEASURED" : "FAIL",
              "erase_us=%" PRIu32 " program_us=%" PRIu32 " verify=%s"
              " radar_frames_2s_before=%" PRIu32 " radar_frames_2s_after=%"
              PRIu32 " est_frames_lost=%" PRIu32 " uart_overrun=%d"
              " bad_frames=%" PRIu32 " ring_overflow=%" PRIu32,
              p7.erase_us, p7.program_us, p7.verify_ok ? "ok" : "MISMATCH",
              p7.frames_before, p7.frames_after, lost, p7.overrun ? 1 : 0,
              r.bad_frames - p7.base.bad_frames,
              r.overflow_bytes - p7.base.overflow_bytes);
    p7.phase = P7_DONE;
    return true;
}

const st_test_t st_p7 = {"P7", "Flash + radar: last 4 KB sector timing",
                         false, p7_start, p7_step, NULL, NULL, NULL};

/* ======================================================================
 * P8 Servo power soak: 200 moves with the radar on (NFR15). A reset is
 * caught at the next boot through the health marker.
 * ==================================================================== */

#define P8_MOVES 200U

static struct {
    enum { P8_CONFIRM, P8_RUN, P8_DONE } state;
    unsigned int moves;
    uint64_t next_move_us;
    uint64_t start_us;
    radar_stats_t base;
} p8;

static void p8_start(uint64_t now)
{
    (void)now;
    memset(&p8, 0, sizeof(p8));
    if (!servo_ready_or_fail("P8")) {
        p8.state = P8_DONE;
        return;
    }
    st_text(0U, "P8 servo soak");
    st_log("200 pan moves of +/-20 deg at %d deg/s with the radar on "
           "(about 2 minutes).", SERVO_MAX_DEG_PER_S);
    st_ask("Power from the power bank or a 5 V 2 A supply. Keep the gimbal "
           "clear. Type y to start.");
    p8.state = P8_CONFIRM;
}

static void p8_line(const char *line, uint64_t now)
{
    if (p8.state != P8_CONFIRM) {
        return;
    }
    if (!st_line_is(line, "y")) {
        st_result("P8", "FAIL", "reason=cancelled_by_user");
        p8.state = P8_DONE;
        return;
    }
    st_attach_servos();
    servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    p8.base = radar_stats();
    p8.start_us = now;
    p8.next_move_us = now + 500000U;
    health_set_marker(ST_P8_MARKER);
    p8.state = P8_RUN;
}

static bool p8_step(uint64_t now)
{
    if (p8.state == P8_DONE) {
        return true;
    }
    if ((p8.state != P8_RUN) || servo_moving(SERVO_PAN)
        || (now < p8.next_move_us)) {
        return false;
    }
    if (p8.moves >= P8_MOVES) {
        health_set_marker(0U);
        radar_stats_t r = radar_stats();
        st_result("P8", "PASS",
                  "moves=%u resets=0 seconds=%" PRIu32 " radar_frames=%"
                  PRIu32 " radar_faults=%" PRIu32 " overflow=%" PRIu32
                  " loop_max_us=%" PRIu32, p8.moves,
                  st_ms(p8.start_us, now) / 1000U,
                  r.frames - p8.base.frames, r.faults - p8.base.faults,
                  r.overflow_bytes - p8.base.overflow_bytes,
                  health_stats().loop_max_us);
        st_centre_servos();
        p8.state = P8_DONE;
        return false;
    }
    servo_set_target(SERVO_PAN, ((p8.moves % 2U) == 0U) ? 200 : -200);
    ++p8.moves;
    health_set_marker(ST_P8_MARKER | p8.moves);
    if ((p8.moves % 20U) == 0U) {
        st_log("P8 %u/%u moves", p8.moves, P8_MOVES);
        st_text(1U, "move %u/%u", p8.moves, P8_MOVES);
    }
    p8.next_move_us = now + 200000U;
    return false;
}

static void p8_stop(void)
{
    health_set_marker(0U);
    st_centre_servos();
}

const st_test_t st_p8 = {"P8", "Servo power soak: 200 moves (moves!)",
                         false, p8_start, p8_step, NULL, p8_line, p8_stop};
