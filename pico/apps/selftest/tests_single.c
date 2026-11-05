/* Single-component self-tests S1-S8. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "buttons.h"
#include "display.h"
#include "feedback.h"
#include "gesture.h"
#include "gfx.h"
#include "gr10_30.h"
#include "link.h"
#include "lockina_config.h"
#include "radar.h"
#include "selftest.h"
#include "servo.h"
#include "touch.h"

/* ======================================================================
 * S1 Display: colour fills at several SPI clocks; time per frame/strip.
 * ==================================================================== */

/* 62.5 MHz is left out: on 2026-10-28 it left the ST7789 blank until the
 * next reboot (a corrupted command byte), so it is not a usable clock.
 */
static const uint32_t s1_clocks[] = {15625000U, 31250000U};
static const uint16_t s1_fills[] = {GFX_RED, GFX_GREEN, GFX_BLUE, GFX_WHITE,
                                    GFX_BLACK};
#define S1_CLOCKS (sizeof(s1_clocks) / sizeof(s1_clocks[0]))
#define S1_FILLS  (sizeof(s1_fills) / sizeof(s1_fills[0]))

static struct {
    enum { S1_FILL, S1_BARS, S1_ASK, S1_DONE } phase;
    unsigned int clock;
    unsigned int fill;
    bool waiting;
    uint64_t until_us;
    uint32_t actual_hz[S1_CLOCKS];
    uint32_t frame_us[S1_CLOCKS];
    uint32_t strip_us[S1_CLOCKS];
} s1;

static void s1_set_clock(void)
{
    s1.actual_hz[s1.clock] = display_set_spi_hz(s1_clocks[s1.clock]);
    display_reset_stats();
    s1.fill = 0U;
    s1.waiting = false;
    s1.phase = S1_FILL;
}

static void s1_start(uint64_t now)
{
    (void)now;
    memset(&s1, 0, sizeof(s1));
    st_action("Watch the screen: 5 colour fills then colour bars with the "
              "SPI clock, for each of %u clocks.", (unsigned int)S1_CLOCKS);
    s1_set_clock();
}

static bool s1_step(uint64_t now)
{
    switch (s1.phase) {
    case S1_FILL:
        if (s1.waiting) {
            if (display_busy()) {
                return false;
            }
            display_stats_t d = display_stats();
            if (d.last_frame_us > s1.frame_us[s1.clock]) {
                s1.frame_us[s1.clock] = d.last_frame_us;
            }
            s1.strip_us[s1.clock] = d.max_strip_us;
            s1.waiting = false;
            if (++s1.fill >= S1_FILLS) {
                uint32_t hz = s1.actual_hz[s1.clock];
                st_text(0U, "SPI %" PRIu32 ".%02" PRIu32 "MHz",
                        hz / 1000000U, (hz % 1000000U) / 10000U);
                st_screen(ST_SCREEN_BARS, 0U);
                s1.until_us = now + 4000000U;
                s1.phase = S1_BARS;
                st_log("S1 spi_hz=%" PRIu32 " frame_us=%" PRIu32
                       " strip_us=%" PRIu32, hz, s1.frame_us[s1.clock],
                       s1.strip_us[s1.clock]);
            }
            return false;
        }
        st_screen(ST_SCREEN_SOLID, s1_fills[s1.fill]);
        s1.waiting = true;
        return false;
    case S1_BARS:
        if (now < s1.until_us) {
            return false;
        }
        if (++s1.clock < S1_CLOCKS) {
            s1_set_clock();
            return false;
        }
        (void)display_set_spi_hz(DISPLAY_SPI_HZ);
        st_ask("Which clocks showed clean colour bars and readable text? "
               "Type the MHz values, e.g. '15 31', or 'none'.");
        s1.phase = S1_ASK;
        return false;
    case S1_ASK:
        return false;
    default:
        return true;
    }
}

static void s1_line(const char *line, uint64_t now)
{
    (void)now;
    if (s1.phase != S1_ASK) {
        return;
    }
    st_result("S1", "MEASURED",
              "spi15_frame_us=%" PRIu32 " spi15_strip_us=%" PRIu32
              " spi31_frame_us=%" PRIu32 " spi31_strip_us=%" PRIu32
              " user_ok_mhz=\"%s\"", s1.frame_us[0], s1.strip_us[0],
              s1.frame_us[1], s1.strip_us[1], line);
    s1.phase = S1_DONE;
}

static void s1_stop(void)
{
    (void)display_set_spi_hz(DISPLAY_SPI_HZ);
}

const st_test_t st_s1 = {"S1", "Display: fills, frame and strip time",
                         false, s1_start, s1_step, NULL, s1_line, s1_stop};

/* ======================================================================
 * S2 Touch: exactly 5 taps -> 5 presses and 5 releases.
 * ==================================================================== */

static struct {
    uint64_t end_us;
    uint64_t done_us;
    uint32_t presses;
    uint32_t releases;
    uint32_t bounces_start;
    uint32_t edges_start;
    uint64_t press_us;
} s2;

static void s2_start(uint64_t now)
{
    memset(&s2, 0, sizeof(s2));
    s2.end_us = now + 60000000U;
    s2.bounces_start = touch_debounce()->bounces;
    s2.edges_start = touch_irq_edges();
    st_text(0U, "S2 touch");
    st_text(1U, "tap 5 times");
    st_action("Tap the touch sensor exactly 5 times (within 60 s).");
}

static void s2_event(const event_t *event, uint64_t now)
{
    if (event->type == EV_TOUCH_PRESS) {
        ++s2.presses;
        s2.press_us = event->t_us;
        st_log("touch press %" PRIu32 " edge_to_event_ms=%" PRIu32,
               s2.presses, st_ms(event->t_us, now));
        st_text(2U, "presses %" PRIu32, s2.presses);
        feedback_play(TONE_BEEP);
    } else if (event->type == EV_TOUCH_RELEASE) {
        ++s2.releases;
        st_log("touch release %" PRIu32 " held_ms=%" PRIu32, s2.releases,
               st_ms(s2.press_us, event->t_us));
    }
    if ((s2.presses >= 5U) && (s2.releases >= 5U) && (s2.done_us == 0U)) {
        s2.done_us = now + 1000000U; /* catch any extra press */
    }
}

static bool s2_step(uint64_t now)
{
    if ((now < s2.end_us) && ((s2.done_us == 0U) || (now < s2.done_us))) {
        return false;
    }
    bool pass = (s2.presses == 5U) && (s2.releases == 5U);
    st_result("S2", pass ? "PASS" : "FAIL",
              "presses=%" PRIu32 " releases=%" PRIu32 " bounces=%" PRIu32
              " irq_edges=%" PRIu32, s2.presses, s2.releases,
              touch_debounce()->bounces - s2.bounces_start,
              touch_irq_edges() - s2.edges_start);
    return true;
}

const st_test_t st_s2 = {"S2", "Touch: press/release events, debounce",
                         false, s2_start, s2_step, s2_event, NULL, NULL};

/* ======================================================================
 * S3 Buttons: A three times, then B three times.
 * ==================================================================== */

static struct {
    uint64_t end_us;
    uint64_t done_us;
    uint32_t press[2];
    uint32_t release[2];
} s3;

static void s3_start(uint64_t now)
{
    memset(&s3, 0, sizeof(s3));
    s3.end_us = now + 60000000U;
    st_text(0U, "S3 buttons");
    st_text(1U, "A x3, then B x3");
    st_action("Press button A (GP20) 3 times, then button B (GP21) 3 times"
              " (within 60 s).");
}

static void s3_event(const event_t *event, uint64_t now)
{
    unsigned int b = (event->arg == BUTTON_A) ? 0U : 1U;
    if (event->type == EV_BUTTON_PRESS) {
        ++s3.press[b];
        st_log("button %c press %" PRIu32, (b == 0U) ? 'A' : 'B',
               s3.press[b]);
        st_text(2U, "A %" PRIu32 "  B %" PRIu32, s3.press[0], s3.press[1]);
        feedback_play(TONE_BEEP);
    } else if (event->type == EV_BUTTON_RELEASE) {
        ++s3.release[b];
    } else {
        return;
    }
    if ((s3.press[0] >= 3U) && (s3.press[1] >= 3U) && (s3.release[1] >= 3U)
        && (s3.done_us == 0U)) {
        s3.done_us = now + 1000000U;
    }
}

static bool s3_step(uint64_t now)
{
    if ((now < s3.end_us) && ((s3.done_us == 0U) || (now < s3.done_us))) {
        return false;
    }
    bool pass = (s3.press[0] == 3U) && (s3.press[1] == 3U)
        && (s3.release[0] == 3U) && (s3.release[1] == 3U);
    st_result("S3", pass ? "PASS" : "FAIL",
              "a_press=%" PRIu32 " a_release=%" PRIu32 " b_press=%" PRIu32
              " b_release=%" PRIu32 " a_bounces=%" PRIu32 " b_bounces=%"
              PRIu32, s3.press[0], s3.release[0], s3.press[1], s3.release[1],
              buttons_debounce(BUTTON_A)->bounces,
              buttons_debounce(BUTTON_B)->bounces);
    return true;
}

const st_test_t st_s3 = {"S3", "Buttons A/B", false, s3_start, s3_step,
                         s3_event, NULL, NULL};

/* ======================================================================
 * S4 Buzzer and LEDs: four rising tones with red, green, blue, white.
 * ==================================================================== */

static const struct {
    uint16_t hz;
    uint8_t r, g, b;
    const char *name;
} s4_steps[] = {
    {500U, 255U, 0U, 0U, "red 500Hz"},
    {1000U, 0U, 255U, 0U, "green 1kHz"},
    {2000U, 0U, 0U, 255U, "blue 2kHz"},
    {4000U, 255U, 255U, 255U, "white 4kHz"},
};
#define S4_STEPS (sizeof(s4_steps) / sizeof(s4_steps[0]))

static struct {
    unsigned int index;
    uint64_t next_us;
    bool asked;
    bool done;
} s4;

static void s4_start(uint64_t now)
{
    memset(&s4, 0, sizeof(s4));
    s4.next_us = now;
    st_text(0U, "S4 buzzer + LEDs");
    st_action("Listen and watch the two RGB LEDs (mute switch off).");
}

static bool s4_step(uint64_t now)
{
    if (s4.done) {
        return true;
    }
    if (s4.asked || (now < s4.next_us)) {
        return false;
    }
    if (s4.index < S4_STEPS) {
        feedback_note_t note = {s4_steps[s4.index].hz, 400U};
        feedback_play_notes(&note, 1U);
        feedback_leds(s4_steps[s4.index].r, s4_steps[s4.index].g,
                      s4_steps[s4.index].b);
        st_text(1U, "%s", s4_steps[s4.index].name);
        st_log("S4 step %u: %s", s4.index + 1U, s4_steps[s4.index].name);
        ++s4.index;
        s4.next_us = now + 1200000U;
        return false;
    }
    feedback_leds(0U, 0U, 255U);
    st_ask("Did you hear 4 rising tones AND see red, green, blue, white? "
           "y/n");
    s4.asked = true;
    return false;
}

static void s4_line(const char *line, uint64_t now)
{
    (void)now;
    if (!s4.asked) {
        return;
    }
    bool yes = st_line_is(line, "y");
    st_result("S4", yes ? "PASS" : "FAIL", "user_confirmed=%s",
              yes ? "yes" : "no");
    s4.done = true;
}

const st_test_t st_s4 = {"S4", "Buzzer tones and LED colours", false,
                         s4_start, s4_step, NULL, s4_line, NULL};

/* ======================================================================
 * S5 Gesture: probe, guided waves for orientation, INT pin activity.
 * ==================================================================== */

static const uint16_t s5_dirs[] = {GR10_UP, GR10_DOWN, GR10_LEFT, GR10_RIGHT,
                                   GR10_FORWARD, GR10_BACKWARD};
#define S5_DIRS (sizeof(s5_dirs) / sizeof(s5_dirs[0]))

static struct {
    enum { S5_LR, S5_UD } phase;
    uint64_t phase_end_us;
    uint32_t seen[2][S5_DIRS];
    uint32_t other[2];
    bool int_idle;
    bool int_last;
    uint32_t int_edges;
    uint32_t start_gestures;
} s5;

static void s5_start(uint64_t now)
{
    memset(&s5, 0, sizeof(s5));
    gesture_stats_t g = gesture_stats();
    s5.int_idle = gesture_int_level();
    s5.int_last = s5.int_idle;
    s5.start_gestures = g.gestures;
    st_log("S5 present=%d product=0x%04X int_idle=%d", g.present ? 1 : 0,
           g.product_id, s5.int_idle ? 1 : 0);
    st_text(0U, "S5 gesture");
    st_text(1U, "wave L -> R");
    st_action("Wave a flat hand from YOUR left to YOUR right, 10-20 cm in "
              "front of the gesture sensor, 3 times (15 s).");
    s5.phase = S5_LR;
    s5.phase_end_us = now + 15000000U;
}

static void s5_event(const event_t *event, uint64_t now)
{
    (void)now;
    if (event->type != EV_GESTURE) {
        return;
    }
    bool matched = false;
    for (unsigned int i = 0U; i < S5_DIRS; ++i) {
        if ((event->arg & s5_dirs[i]) != 0U) {
            ++s5.seen[s5.phase][i];
            matched = true;
        }
    }
    if (!matched) {
        ++s5.other[s5.phase];
    }
    st_log("gesture %s (0x%04X) int_now=%d user=%s", gesture_name(event->arg),
           event->arg, gesture_int_level() ? 1 : 0,
           gesture_user_name(event->arg));
    st_text(2U, "%s", gesture_user_name(event->arg));
}

static const char *s5_top(unsigned int phase)
{
    unsigned int best = 0U;
    for (unsigned int i = 1U; i < S5_DIRS; ++i) {
        if (s5.seen[phase][i] > s5.seen[phase][best]) {
            best = i;
        }
    }
    return (s5.seen[phase][best] == 0U) ? "none"
                                        : gesture_name(s5_dirs[best]);
}

static bool s5_step(uint64_t now)
{
    bool level = gesture_int_level();
    if (level != s5.int_last) {
        ++s5.int_edges;
        s5.int_last = level;
    }
    if (now < s5.phase_end_us) {
        return false;
    }
    if (s5.phase == S5_LR) {
        s5.phase = S5_UD;
        s5.phase_end_us = now + 15000000U;
        st_text(1U, "wave top -> bottom");
        st_action("Now wave from the TOP down to the BOTTOM, 3 times (15 s).");
        return false;
    }
    gesture_stats_t g = gesture_stats();
    const char *lr = s5_top(0U);
    const char *ud = s5_top(1U);
    bool rotated = (strcmp(lr, "UP") == 0) || (strcmp(lr, "DOWN") == 0);
    st_result("S5", g.present ? "MEASURED" : "FAIL",
              "present=%d product=0x%04X gestures=%" PRIu32
              " left_to_right_seen=%s top_to_bottom_seen=%s"
              " axes_rotated=%d int_idle=%d int_edges=%" PRIu32
              " i2c_errors=%" PRIu32 " max_poll_us=%" PRIu32,
              g.present ? 1 : 0, g.product_id,
              g.gestures - s5.start_gestures, lr, ud, rotated ? 1 : 0,
              s5.int_idle ? 1 : 0, s5.int_edges, g.i2c_errors,
              g.max_poll_us);
    if (s5.int_edges > 0U) {
        st_log("S5 INT idles %s and toggled on gestures: active %s.",
               s5.int_idle ? "high" : "low", s5.int_idle ? "low" : "high");
    } else {
        st_log("S5 INT never changed: check the INT wire on GP0.");
    }
    return true;
}

const st_test_t st_s5 = {"S5", "Gesture: probe, 30 s of waves, INT level",
                         false, s5_start, s5_step, s5_event, NULL, NULL};

/* Live gesture monitor: operator-paced, with no direction prompts/timer.
 * Counts describe interpreted sensor events, not physical pass accuracy.
 */
static struct {
    uint64_t start_us;
    uint64_t next_status_us;
    uint32_t counts[4]; /* user's right, left, down, up */
    uint32_t other;
    uint32_t total;
    uint32_t start_errors;
    bool finished;
} gl;

static void gl_report(uint64_t now)
{
    gesture_stats_t g = gesture_stats();
    st_result("GL", g.present ? "MEASURED" : "FAIL",
              "duration_ms=%" PRIu32 " events=%" PRIu32
              " right=%" PRIu32 " left=%" PRIu32 " down=%" PRIu32
              " up=%" PRIu32 " other=%" PRIu32 " i2c_errors=%" PRIu32,
              st_ms(gl.start_us, now), gl.total, gl.counts[0], gl.counts[1],
              gl.counts[2], gl.counts[3], gl.other,
              g.i2c_errors - gl.start_errors);
}

static void gl_counts(void)
{
    st_text(4U, "Events %" PRIu32, gl.total);
    st_text(5U, "Right %" PRIu32 " Left %" PRIu32,
            gl.counts[0], gl.counts[1]);
    st_text(6U, "Down %" PRIu32 " Up %" PRIu32,
            gl.counts[2], gl.counts[3]);
}

static void gl_clear(uint64_t now)
{
    memset(&gl, 0, sizeof(gl));
    gl.start_us = now;
    gl.start_errors = gesture_stats().i2c_errors;
    st_text(2U, "Waiting for gesture");
    st_text(3U, "raw --");
    gl_counts();
    st_log("GESTURE_LIVE cleared; counts are sensor events, not pass scores");
}

static void gl_start(uint64_t now)
{
    servo_detach(SERVO_PAN);
    servo_detach(SERVO_TILT);
    st_text(0U, "Gesture live");
    st_text(1U, "A clear  B finish");
    gl_clear(now);
    st_action("Wave at your own pace. Read the interpreted direction and "
              "counts on screen. A or 'clear' saves and clears counts; "
              "B, 'done' or 'stop' finishes. Servos are inactive.");
}

static bool gl_step(uint64_t now)
{
    if (now >= gl.next_status_us) {
        gl.next_status_us = now + 1000000U;
        st_text(7U, "radar %" PRIu32 " fps err %" PRIu32,
                radar_stats().fps,
                gesture_stats().i2c_errors - gl.start_errors);
    }
    return gl.finished;
}

static void gl_event(const event_t *event, uint64_t now)
{
    if (event->type == EV_BUTTON_PRESS) {
        if (event->arg == BUTTON_A) {
            gl_report(now);
            gl_clear(now);
        } else if (event->arg == BUTTON_B) {
            gl.finished = true;
        }
        return;
    }
    if (event->type != EV_GESTURE) {
        return;
    }
    switch (event->arg) {
    case GESTURE_USER_LEFT_TO_RIGHT: ++gl.counts[0]; break;
    case GESTURE_USER_RIGHT_TO_LEFT: ++gl.counts[1]; break;
    case GESTURE_USER_TOP_TO_BOTTOM: ++gl.counts[2]; break;
    case GESTURE_USER_BOTTOM_TO_TOP: ++gl.counts[3]; break;
    default: ++gl.other; break;
    }
    ++gl.total;
    st_text(2U, "%s", gesture_user_name(event->arg));
    st_text(3U, "raw %s 0x%04X", gesture_name(event->arg), event->arg);
    gl_counts();
    st_log("GESTURE_LIVE event=%" PRIu32 " user=%s raw=%s mask=0x%04X",
           gl.total, gesture_user_name(event->arg), gesture_name(event->arg),
           event->arg);
}

static void gl_line(const char *line, uint64_t now)
{
    if (st_line_is(line, "clear")) {
        gl_report(now);
        gl_clear(now);
    } else if (st_line_is(line, "done")) {
        gl.finished = true;
    }
}

static void gl_stop(void)
{
    gl_report(time_us_64());
}

const st_test_t st_gesture_live = {
    "GL", "Gesture live (no timer)", false,
    gl_start, gl_step, gl_event, gl_line, gl_stop
};

/* ======================================================================
 * S6 Radar: 10 s of frames, errors and live targets.
 * ==================================================================== */

static struct {
    uint64_t start_us;
    uint64_t next_print_us;
    radar_stats_t base;
    uint32_t reports;
} s6;

static void s6_start(uint64_t now)
{
    memset(&s6, 0, sizeof(s6));
    s6.start_us = now;
    s6.next_print_us = now;
    s6.base = radar_stats();
    st_drain_radar();
    st_text(0U, "S6 radar");
    st_action("Sit or move in front of the radar for 10 s.");
}

static bool s6_step(uint64_t now)
{
    ld2450_report_t report;
    while (radar_next_report(&report, NULL)) {
        ++s6.reports;
        if (now >= s6.next_print_us) {
            s6.next_print_us = now + 1000000U;
            char line[96];
            int n = snprintf(line, sizeof(line), "radar");
            for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
                const ld2450_target_t *t = &report.targets[i];
                if (t->present && (n > 0) && ((size_t)n < sizeof(line))) {
                    n += snprintf(line + n, sizeof(line) - (size_t)n,
                                  " T%u x=%d y=%d v=%d", i + 1U,
                                  (int)t->x_mm, (int)t->y_mm,
                                  (int)t->speed_cm_s);
                }
            }
            st_log("%s", line);
        }
    }
    if (st_ms(s6.start_us, now) < 10000U) {
        return false;
    }
    radar_stats_t r = radar_stats();
    uint32_t frames = r.frames - s6.base.frames;
    uint32_t bad = r.bad_frames - s6.base.bad_frames;
    uint32_t ovf = r.overflow_bytes - s6.base.overflow_bytes;
    bool pass = (frames >= 50U) && (bad == 0U) && (ovf == 0U);
    st_result("S6", pass ? "PASS" : "FAIL",
              "frames=%" PRIu32 " fps_x10=%" PRIu32 " bad_frames=%" PRIu32
              " overflow_bytes=%" PRIu32 " ring_high_water=%" PRIu32
              " reports_dropped=%" PRIu32, frames, frames, bad, ovf,
              r.ring_high_water, r.reports_dropped - s6.base.reports_dropped);
    return true;
}

const st_test_t st_s6 = {"S6", "Radar: 10 s frame rate, errors, targets",
                         true, s6_start, s6_step, NULL, NULL, NULL};

/* ======================================================================
 * S7 Servo identify: sweep each servo header pin, ask what moved.
 * ==================================================================== */

static const unsigned int s7_pins[] = SERVO_S7_CANDIDATES;
#define S7_PINS (sizeof(s7_pins) / sizeof(s7_pins[0]))
#define S7_SWEEP_DDEG 200
#define S7_SPEED_DEG_S 20

static struct {
    enum { S7_CONFIRM, S7_HOLD, S7_POS, S7_NEG, S7_ZERO, S7_ASK_WHICH,
           S7_ASK_DIR, S7_FINISH, S7_DONE } phase;
    unsigned int index;
    uint64_t wait_us;
    char which;        /* p, t or n for the current pin */
    int pan_pin;
    int tilt_pin;
    int pan_sign;
    int tilt_sign;
} s7;

static void s7_start(uint64_t now)
{
    (void)now;
    memset(&s7, 0, sizeof(s7));
    s7.pan_pin = -1;
    s7.tilt_pin = -1;
    servo_detach(SERVO_PAN);
    servo_detach(SERVO_TILT);
    st_text(0U, "S7 servo identify");
    st_log("This test drives each pin in SERVO_S7_CANDIDATES, one at a time"
           " (tilt GP%u is never driven):", SERVO_TILT_PIN);
    st_log("  centre (1500 us) for 1 s, then +20 deg, -20 deg, back to "
           "centre at 20 deg/s.");
    st_log("  The first pulse may jump the servo to centre quickly.");
    st_ask("Keep hands and cables clear of the gimbal. Type y to start, "
           "n to cancel.");
    s7.phase = S7_CONFIRM;
}

static void s7_attach_current(uint64_t now)
{
    servo_cal_t cal = servo_default_cal(SERVO_PAN);
    cal.limit_ddeg = S7_SWEEP_DDEG;
    cal.sign = 1;
    servo_attach(SERVO_PAN, s7_pins[s7.index], &cal);
    servo_set_speed(SERVO_PAN, S7_SPEED_DEG_S);
    servo_set_ease(SERVO_PAN, false);
    st_text(1U, "pin GP%u", s7_pins[s7.index]);
    st_action("Watch the gimbal: GP%u moving now.", s7_pins[s7.index]);
    s7.wait_us = now + 1000000U;
    s7.phase = S7_HOLD;
}

static bool s7_settled(uint64_t now)
{
    if (servo_moving(SERVO_PAN)) {
        s7.wait_us = now + 500000U;
        return false;
    }
    return now >= s7.wait_us;
}

static void s7_next_pin(uint64_t now)
{
    servo_detach(SERVO_PAN);
    if (++s7.index < S7_PINS) {
        s7_attach_current(now);
    } else {
        s7.phase = S7_FINISH;
    }
}

static bool s7_step(uint64_t now)
{
    switch (s7.phase) {
    case S7_HOLD:
        if (now >= s7.wait_us) {
            servo_set_target(SERVO_PAN, S7_SWEEP_DDEG);
            s7.wait_us = now + 500000U;
            s7.phase = S7_POS;
        }
        break;
    case S7_POS:
        if (s7_settled(now)) {
            servo_set_target(SERVO_PAN, -S7_SWEEP_DDEG);
            s7.wait_us = now + 500000U;
            s7.phase = S7_NEG;
        }
        break;
    case S7_NEG:
        if (s7_settled(now)) {
            servo_set_target(SERVO_PAN, 0);
            s7.wait_us = now + 500000U;
            s7.phase = S7_ZERO;
        }
        break;
    case S7_ZERO:
        if (s7_settled(now)) {
            st_ask("GP%u: what moved? p = pan (turns left/right), t = tilt "
                   "(nods up/down), n = nothing", s7_pins[s7.index]);
            s7.phase = S7_ASK_WHICH;
        }
        break;
    case S7_FINISH: {
        st_session.pan_known = (s7.pan_pin >= 0);
        st_session.tilt_known = SERVO_TILT_ENABLED && (s7.tilt_pin >= 0);
        if (st_session.pan_known) {
            st_session.pan_pin = (unsigned int)s7.pan_pin;
            st_session.pan_cal.sign = s7.pan_sign;
        }
        if (st_session.tilt_known) {
            st_session.tilt_pin = (unsigned int)s7.tilt_pin;
            st_session.tilt_cal.sign = s7.tilt_sign;
        }
        st_attach_servos();
        st_log("Put these in pico/include/lockina_config.h:");
        if (st_session.pan_known) {
            st_log("  #define SERVO_PAN_PIN  %dU", s7.pan_pin);
            st_log("  #define SERVO_PAN_SIGN %d", s7.pan_sign);
        }
        if (st_session.tilt_known) {
            st_log("  #define SERVO_TILT_PIN  %dU", s7.tilt_pin);
            st_log("  #define SERVO_TILT_SIGN %d", s7.tilt_sign);
        }
        st_result("S7", st_session.pan_known ? "MEASURED" : "FAIL",
                  "pan_pin=%d pan_sign=%d tilt_pin=%d tilt_sign=%d",
                  s7.pan_pin, s7.pan_sign, s7.tilt_pin, s7.tilt_sign);
        s7.phase = S7_DONE;
        break;
    }
    case S7_DONE:
        return true;
    default:
        break;
    }
    return false;
}

static void s7_line(const char *line, uint64_t now)
{
    switch (s7.phase) {
    case S7_CONFIRM:
        if (st_line_is(line, "y")) {
            s7.index = 0U;
            s7_attach_current(now);
        } else {
            st_result("S7", "FAIL", "reason=cancelled_by_user");
            s7.phase = S7_DONE;
        }
        break;
    case S7_ASK_WHICH:
        if (st_line_is(line, "p") || st_line_is(line, "t")) {
            s7.which = line[0] | 0x20;
            st_ask("GP%u: on its FIRST move, did the screen go %s?",
                   s7_pins[s7.index],
                   (s7.which == 'p')
                       ? "to YOUR left or YOUR right (sitting in front)? l/r"
                       : "up or down? u/d");
            s7.phase = S7_ASK_DIR;
        } else {
            st_log("GP%u: nothing", s7_pins[s7.index]);
            s7_next_pin(now);
        }
        break;
    case S7_ASK_DIR: {
        int sign = (st_line_is(line, "l") || st_line_is(line, "u")) ? 1 : -1;
        if (s7.which == 'p') {
            if (s7.pan_pin >= 0) {
                st_log("Note: pan was already GP%d; using GP%u.", s7.pan_pin,
                       s7_pins[s7.index]);
            }
            s7.pan_pin = (int)s7_pins[s7.index];
            s7.pan_sign = sign;
        } else {
            if (s7.tilt_pin >= 0) {
                st_log("Note: tilt was already GP%d; using GP%u.",
                       s7.tilt_pin, s7_pins[s7.index]);
            }
            s7.tilt_pin = (int)s7_pins[s7.index];
            s7.tilt_sign = sign;
        }
        st_log("GP%u: %s, sign %+d", s7_pins[s7.index],
               (s7.which == 'p') ? "pan" : "tilt", sign);
        s7_next_pin(now);
        break;
    }
    default:
        break;
    }
}

static void s7_stop(void)
{
    if (s7.phase != S7_DONE) {
        servo_detach(SERVO_PAN);
    }
}

const st_test_t st_s7 = {"S7", "Servo identify: pan candidates (moves!)",
                         false, s7_start, s7_step, NULL, s7_line, s7_stop};

/* ======================================================================
 * S8 Link: HELLO/heartbeats with the XIAO, CRC errors, round-trip time.
 * ==================================================================== */

static struct {
    uint64_t start_us;
    uint64_t next_send_us;
    unsigned int sent;
    unsigned int acks;
    uint32_t rtt_max_us;
    uint32_t rtt_sum_us;
    link_stats_t base;
} s8;

static void s8_start(uint64_t now)
{
    memset(&s8, 0, sizeof(s8));
    s8.start_us = now;
    s8.next_send_us = now + 1000000U;
    s8.base = link_stats();
    st_text(0U, "S8 XIAO link");
    st_log("S8 link is %s; listening 10 s, sending 5 MOTION stop frames.",
           link_up() ? "UP" : "down");
}

static void s8_event(const event_t *event, uint64_t now)
{
    (void)now;
    if (event->type == EV_MOTION_ACKED) {
        uint32_t rtt = (uint32_t)event->v1;
        ++s8.acks;
        s8.rtt_sum_us += rtt;
        if (rtt > s8.rtt_max_us) {
            s8.rtt_max_us = rtt;
        }
        st_log("ACK rtt_us=%" PRIu32, rtt);
    } else if (event->type == EV_LINK_HELLO) {
        st_log("HELLO from role %u, protocol %" PRId32, event->arg,
               event->v1);
    } else if ((event->type == EV_LINK_UP) || (event->type == EV_LINK_DOWN)) {
        st_log("EVENT %s", event_name(event->type));
    }
}

static bool s8_step(uint64_t now)
{
    if ((s8.sent < 5U) && (now >= s8.next_send_us)) {
        if (link_send_motion(false)) {
            ++s8.sent;
        }
        s8.next_send_us = now + 1000000U;
    }
    if (st_ms(s8.start_us, now) < 10000U) {
        return false;
    }
    link_stats_t l = link_stats();
    uint32_t hb = l.ll.heartbeats_rx - s8.base.ll.heartbeats_rx;
    uint32_t crc = l.bad_crc - s8.base.bad_crc;
    bool pass = link_up() && (hb >= 8U) && (crc == 0U) && (s8.acks == 5U);
    st_result("S8", pass ? "PASS" : "FAIL",
              "link_up=%d heartbeats_rx=%" PRIu32 " crc_errors=%" PRIu32
              " bad_len=%" PRIu32 " skipped_bytes=%" PRIu32 " sent=%u"
              " acks=%u rtt_avg_us=%" PRIu32 " rtt_max_us=%" PRIu32
              " retries=%" PRIu32 " hellos=%" PRIu32, link_up() ? 1 : 0, hb,
              crc, l.bad_len - s8.base.bad_len,
              l.skipped_bytes - s8.base.skipped_bytes, s8.sent, s8.acks,
              (s8.acks != 0U) ? s8.rtt_sum_us / s8.acks : 0U, s8.rtt_max_us,
              l.ll.retries - s8.base.ll.retries,
              l.ll.hellos_rx - s8.base.ll.hellos_rx);
    return true;
}

const st_test_t st_s8 = {"S8", "Link: HELLO, heartbeats, CRC, RTT", false,
                         s8_start, s8_step, s8_event, NULL, NULL};
