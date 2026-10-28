/* LOCKINA base demo.
 *
 * 1. The gimbal pans toward the person the radar sees, smoothly and only
 *    when the averaged bearing leaves the deadband. Radar samples taken
 *    while the gimbal moves (and SETTLE_MS after) are not used.
 * 2. A touch asks the XIAO for a photo once the gimbal has settled.
 * Button A toggles tracking, button B re-centres, a left/right hand wave
 * over the gesture sensor nudges the pan and pauses tracking for 5 s.
 * Tilt is never driven (SERVO_TILT_ENABLED 0).
 *
 * Every tunable is in lockina_config.h. One summary line per second.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "feedback.h"
#include "gesture.h"
#include "gfx.h"
#include "gr10_30.h"
#include "health.h"
#include "link.h"
#include "lockina_config.h"
#include "radar.h"
#include "servo.h"
#include "touch.h"
#include "tracker.h"

#define TEXT_LINES      8U
#define TEXT_CHARS      20U
#define LINE_CAPTURE    6U
#define FLASH_US        1000000U

/* ---- Status screen ---------------------------------------------------- */

static char text[TEXT_LINES][TEXT_CHARS + 1U];
static uint16_t text_colour[TEXT_LINES];

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    gfx_strip_t strip = {pixels, y0, rows};
    (void)ctx;
    gfx_fill(&strip, GFX_BLACK);
    for (unsigned int i = 0U; i < TEXT_LINES; ++i) {
        gfx_text(&strip, 4, 8 + (int)i * 28, text[i], text_colour[i], 2);
    }
}

/* Changes one line; only redraws it if the text or colour changed. */
static void set_line(unsigned int index, uint16_t colour, bool urgent,
                     const char *fmt, ...)
{
    char next[TEXT_CHARS + 1U];
    va_list args;

    va_start(args, fmt);
    vsnprintf(next, sizeof(next), fmt, args);
    va_end(args);
    if ((strcmp(next, text[index]) == 0) && (text_colour[index] == colour)) {
        return;
    }
    memcpy(text[index], next, sizeof(next));
    text_colour[index] = colour;
    uint16_t y = (uint16_t)(8U + index * 28U);
    if (urgent) {
        uint32_t mask = (1U << (y / DISPLAY_STRIP_ROWS))
            | (1U << ((y + 15U) / DISPLAY_STRIP_ROWS));
        display_invalidate_urgent(mask);
    } else {
        display_invalidate_rows(y, 16U);
    }
}

/* "+12.3" from ddeg, integer only. */
static const char *ddeg_str(char *buf, size_t size, int32_t ddeg)
{
    int32_t mag = (ddeg < 0) ? -ddeg : ddeg;
    snprintf(buf, size, "%c%" PRId32 ".%" PRId32, (ddeg < 0) ? '-' : '+',
             mag / 10, mag % 10);
    return buf;
}

/* ---- LEDs ------------------------------------------------------------- */

static uint64_t led_flash_until;
static int idle_led = -1;  /* idle colour last sent: 1 green, 0 blue */

static void leds_flash(uint8_t r, uint8_t g, uint8_t b, uint64_t now)
{
    feedback_leds(r, g, b);
    led_flash_until = now + FLASH_US;
}

/* ---- Tracking --------------------------------------------------------- */

static tracker_t trk;
static bool tracking_on = true;
static uint64_t tracking_paused_until;
static bool motion_sent;   /* MOTION start sent, stop still owed */
static uint32_t gestures_ignored;

static void start_move(int32_t target_ddeg)
{
    servo_set_target(SERVO_PAN, target_ddeg);
    if (servo_moving(SERVO_PAN) && link_up() && !motion_sent) {
        motion_sent = link_send_motion(true);
    }
}

static tracker_cfg_t tracker_config(void)
{
    tracker_cfg_t cfg;
    cfg.min_range_mm = MIN_RANGE_MM;
    cfg.max_range_mm = MAX_RANGE_MM;
    cfg.speed_min_cm_s = SPEED_MIN_CM_S;
    cfg.radar_sign = RADAR_TO_PAN_SIGN;
    cfg.radar_offset_ddeg = RADAR_TO_PAN_OFFSET_DDEG;
    cfg.limit_ddeg = SERVO_PAN_LIMIT_DDEG;
    cfg.deadband_ddeg = TRACK_DEADBAND_DDEG;
    cfg.min_samples = TRACK_MIN_SAMPLES;
    cfg.confirm_windows = TRACK_CONFIRM_WINDOWS;
    cfg.period_us = TRACK_PERIOD_MS * 1000U;
    cfg.settle_us = SETTLE_MS * 1000U;
    cfg.return_us = RETURN_CENTRE_MS * 1000U;
    cfg.return_enabled = (RETURN_CENTRE_ENABLED != 0);
    return cfg;
}

/* ---- Capture ---------------------------------------------------------- */

typedef enum {
    CAP_IDLE = 0,
    CAP_WAIT_SETTLE,
    CAP_WAIT_DONE
} capture_state_t;

static struct {
    capture_state_t state;
    uint64_t touch_us;
    uint64_t settle_deadline_us;
    uint64_t done_deadline_us;
    uint8_t req;
    uint32_t ok;
    uint32_t failed;
    const char *last;
} cap = {CAP_IDLE, 0U, 0U, 0U, 0U, 0U, 0U, "none"};

static void capture_failed(const char *why, uint64_t now)
{
    ++cap.failed;
    cap.last = why;
    cap.state = CAP_IDLE;
    set_line(LINE_CAPTURE, GFX_RED, true, "Capture failed");
    feedback_play(TONE_ERROR);
    leds_flash(255U, 0U, 0U, now);
    printf("CAPTURE failed req=%u reason=%s after_ms=%" PRIu32 "\n",
           cap.req, why, (uint32_t)((now - cap.touch_us) / 1000U));
}

static void capture_send(uint64_t now)
{
    cap.req = link_request_capture();
    if (cap.req == 0U) {
        capture_failed("queue_full", now);
        return;
    }
    cap.state = CAP_WAIT_DONE;
    /* Retries end 800 ms after sending; then allow the camera time. */
    cap.done_deadline_us = now + (CAPTURE_TIMEOUT_MS * 1000ULL);
    feedback_play(TONE_BEEP);
    feedback_leds(255U, 200U, 0U);
    set_line(LINE_CAPTURE, GFX_YELLOW, true, "Capturing...");
    printf("CAPTURE request req=%u wait_ms=%" PRIu32 "\n", cap.req,
           (uint32_t)((now - cap.touch_us) / 1000U));
}

static void capture_touch(const event_t *event, uint64_t now)
{
    if (cap.state != CAP_IDLE) {
        return; /* one photo at a time */
    }
    cap.touch_us = event->t_us;
    if (!link_up()) {
        cap.req = 0U;
        capture_failed("no_link", now);
        set_line(LINE_CAPTURE, GFX_RED, true, "No XIAO link");
        return;
    }
    cap.state = CAP_WAIT_SETTLE;
    cap.settle_deadline_us = now + (CAPTURE_SETTLE_WAIT_MS * 1000ULL);
    /* Visible at once (NFR1) even if the photo waits for the gimbal. */
    set_line(LINE_CAPTURE, GFX_YELLOW, true, "Hold still...");
}

static void capture_poll(uint64_t now)
{
    if (cap.state == CAP_WAIT_SETTLE) {
        bool settled = !servo_any_moving() && (now >= trk.blank_until_us);
        if (settled || (now >= cap.settle_deadline_us)) {
            capture_send(now);
        }
    } else if ((cap.state == CAP_WAIT_DONE) && (now >= cap.done_deadline_us)) {
        capture_failed("timeout", now);
    }
}

static void capture_event(const event_t *event, uint64_t now)
{
    if ((cap.state != CAP_WAIT_DONE) || (event->arg != cap.req)) {
        return;
    }
    if (event->type == EV_CAPTURE_FAILED) {
        capture_failed("no_ack", now);
        return;
    }
    if (event->v1 != 0) {
        capture_failed("camera", now);
        return;
    }
    uint32_t kb = ((uint32_t)event->v2 + 512U) / 1024U;
    ++cap.ok;
    cap.last = "saved";
    cap.state = CAP_IDLE;
    set_line(LINE_CAPTURE, GFX_GREEN, true, "Photo saved (%" PRIu32 " KB)",
             kb);
    feedback_play(TONE_OK);
    leds_flash(0U, 255U, 0U, now);
    printf("CAPTURE done req=%u bytes=%" PRId32 " touch_to_done_ms=%" PRIu32
           "\n", cap.req, event->v2,
           (uint32_t)((now - cap.touch_us) / 1000U));
}

/* ---- Inputs ----------------------------------------------------------- */

static void pause_tracking(uint64_t now)
{
    tracking_paused_until = now + (GESTURE_PAUSE_MS * 1000ULL);
    tracker_reset_window(&trk, now);
}

static void handle_event(const event_t *event, uint64_t now)
{
    switch (event->type) {
    case EV_TOUCH_PRESS:
        capture_touch(event, now);
        break;
    case EV_CAPTURE_DONE:
    case EV_CAPTURE_FAILED:
        capture_event(event, now);
        break;
    case EV_BUTTON_PRESS:
        if (event->arg == BUTTON_A) {
            tracking_on = !tracking_on;
            tracker_reset_window(&trk, now);
            feedback_play(TONE_BEEP);
            printf("BUTTON A tracking %s\n", tracking_on ? "on" : "off");
        } else {
            start_move(0);
            pause_tracking(now);
            feedback_play(TONE_BEEP);
            puts("BUTTON B re-centre");
        }
        break;
    case EV_GESTURE: {
        int32_t step = 0;
        /* The sensor sits beside the moving head: ignore anything seen
         * while the head moves or settles, it may be the head itself.
         */
        if (!GESTURE_NUDGE_ENABLED || !tracking_on
            || servo_moving(SERVO_PAN) || (now < trk.blank_until_us)) {
            ++gestures_ignored;
            break;
        }
        if ((event->arg & GESTURE_USER_LEFT_TO_RIGHT) != 0U) {
            step = -GESTURE_NUDGE_DDEG;  /* toward the user's right */
        } else if ((event->arg & GESTURE_USER_RIGHT_TO_LEFT) != 0U) {
            step = GESTURE_NUDGE_DDEG;
        }
        if (step != 0) {
            start_move(servo_target(SERVO_PAN) + step);
            pause_tracking(now);
            printf("GESTURE %s nudge %+" PRId32 " ddeg\n",
                   gesture_name(event->arg), step);
        }
        break;
    }
    case EV_SERVO_SETTLED:
        if ((event->arg == SERVO_PAN) && motion_sent) {
            (void)link_send_motion(false);
            motion_sent = false;
        }
        break;
    case EV_LINK_UP:
    case EV_LINK_DOWN:
    case EV_RADAR_FAULT:
    case EV_RADAR_OK:
        printf("EVENT %s\n", event_name(event->type));
        break;
    default:
        break;
    }
}

/* ---- Main ------------------------------------------------------------- */

static void update_screen(uint64_t now)
{
    char a[12];
    radar_stats_t r = radar_stats();
    bool paused = now < tracking_paused_until;

    set_line(1U, link_up() ? GFX_GREEN : GFX_RED, false, "link %s",
             link_up() ? "UP" : "down");
    set_line(2U, r.online ? GFX_WHITE : GFX_RED, false,
             "radar %" PRIu32 " fps", r.fps);
    if (trk.have_target) {
        set_line(3U, GFX_CYAN, false, "target %s",
                 ddeg_str(a, sizeof(a), trk.last_bearing_ddeg));
    } else {
        set_line(3U, GFX_GREY, false, "no target");
    }
    set_line(4U, GFX_WHITE, false, "pan %s",
             ddeg_str(a, sizeof(a), servo_angle(SERVO_PAN)));
    set_line(5U, tracking_on ? GFX_GREEN : GFX_GREY, false, "tracking %s",
             !tracking_on ? "OFF" : (paused ? "paused" : "ON"));
}

static void log_summary(uint64_t now)
{
    char a[12];
    char b[12];
    radar_stats_t r = radar_stats();
    health_stats_t h = health_stats();

    printf("DEMO t=%" PRIu32 "s track=%s pan=%s target=%s x=%" PRId32
           " y=%" PRId32 " fps=%" PRIu32 " samples=%" PRIu32 " blanked=%"
           PRIu32 " moves=%" PRIu32 " returns=%" PRIu32 " link=%s photos=%"
           PRIu32 "/%" PRIu32 " last=%s gestures_ignored=%" PRIu32
           " loop_max=%" PRIu32 "us\n",
           (uint32_t)(now / 1000000U),
           !tracking_on ? "off"
                        : ((now < tracking_paused_until) ? "paused" : "on"),
           ddeg_str(a, sizeof(a), servo_angle(SERVO_PAN)),
           trk.have_target ? ddeg_str(b, sizeof(b), trk.last_bearing_ddeg)
                           : "none",
           trk.last_x_mm, trk.last_y_mm, r.fps, trk.samples, trk.blanked,
           trk.moves, trk.returns, link_up() ? "up" : "down", cap.ok,
           cap.ok + cap.failed, cap.last, gestures_ignored, h.loop_max_us);
    health_reset_loop_max();
}

int main(void)
{
    stdio_init_all();
    reset_info_t reset = health_boot();
    events_init();
    sleep_ms(1500U); /* boot only: lets the USB console attach */

    printf("\nLOCKINA base demo. Reset: %s, boots since power-on %" PRIu32
           ", watchdog resets %" PRIu32 "\n", health_reset_name(reset.reason),
           reset.boots, reset.watchdog_resets);
    health_print_unconfirmed();

    touch_init();
    buttons_init();
    radar_init();
    link_init();
    feedback_init();
    servo_init();
    (void)gesture_init();
    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, NULL);

    /* NFR16: start centred. Tilt is never driven when disabled. */
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
    if (SERVO_TILT_ENABLED) {
        servo_cal_t tilt_cal = servo_default_cal(SERVO_TILT);
        servo_attach(SERVO_TILT, SERVO_TILT_PIN, &tilt_cal);
        servo_set_target(SERVO_TILT, SERVO_TILT_HOLD_DDEG);
    }
    tracker_cfg_t cfg = tracker_config();
    tracker_init(&trk, &cfg, time_us_64());

    set_line(0U, GFX_YELLOW, false, "LOCKINA demo");
    set_line(LINE_CAPTURE, GFX_GREY, false, "touch = photo");
    set_line(7U, GFX_GREY, false, "A track  B centre");
    display_invalidate(DISPLAY_ALL_STRIPS);
    feedback_play(TONE_STARTUP);
    health_start_watchdog();
    puts("Demo running. A: tracking on/off, B: re-centre, touch: photo.");

    uint64_t next_second = time_us_64() + 1000000U;
    for (;;) {
        uint64_t now = time_us_64();
        touch_poll(now);
        buttons_poll(now);
        radar_poll(now);
        link_poll(now);
        gesture_poll(now);
        servo_poll(now);
        feedback_poll(now);
        display_poll(now);
        health_poll(now);

        event_t event;
        while (events_get(&event)) {
            handle_event(&event, now);
        }

        /* Radar: always drained so the ring never overflows; samples are
         * blanked while the gimbal moves and SETTLE_MS after.
         */
        bool moving = servo_moving(SERVO_PAN);
        if (moving) {
            tracker_note_motion(&trk, now);
        }
        ld2450_report_t report;
        while (radar_next_report(&report, NULL)) {
            tracker_feed(&trk, &report, moving, now);
        }

        /* Decide only when a move is allowed, so a return to centre is
         * not used up while tracking is paused or a photo is pending.
         */
        bool may_move = tracking_on && (now >= tracking_paused_until)
            && (cap.state == CAP_IDLE) && !moving;
        int32_t target = 0;
        tracker_action_t action = may_move
            ? tracker_decide(&trk, servo_angle(SERVO_PAN), &target, now)
            : TRACK_HOLD;
        if (action != TRACK_HOLD) {
            char a[12];
            printf("TRACK %s to %s\n",
                   (action == TRACK_MOVE) ? "move" : "return",
                   ddeg_str(a, sizeof(a), target));
            start_move(target);
        }
        capture_poll(now);

        if ((led_flash_until != 0U) && (now >= led_flash_until)) {
            led_flash_until = 0U;
            idle_led = -1;  /* restore the idle colour below */
        }
        if ((led_flash_until == 0U) && (cap.state == CAP_IDLE)) {
            int mode = tracking_on ? 1 : 0;
            if (mode != idle_led) {
                idle_led = mode;
                if (tracking_on) {
                    feedback_leds(0U, 80U, 0U);  /* green: tracking */
                } else {
                    feedback_leds(0U, 0U, 120U); /* blue: tracking off */
                }
            }
        } else {
            idle_led = -1;
        }
        if (now >= next_second) {
            next_second += 1000000U;
            update_screen(now);
            log_summary(now);
        }
    }
}
