/* LOCKINA self-test firmware: USB serial menu for component and pairwise
 * tests. Type a test ID (s1..s8, p1..p8) and Enter; "stop" aborts.
 * The servos stay off until a servo test is started and confirmed.
 */
#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "buttons.h"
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

#define LINE_MAX        40U
#define TEXT_CHARS      21U
#define IDLE_STATUS_US  10000000U

st_session_t st_session;

static const st_test_t *const tests[] = {
    &st_s1, &st_s2, &st_s3, &st_s4, &st_s5, &st_s6, &st_s7, &st_s8,
    &st_p1, &st_p2, &st_p3, &st_p4, &st_p5, &st_p6, &st_p7, &st_p8
};
#define TEST_COUNT (sizeof(tests) / sizeof(tests[0]))

static const st_test_t *active;
static char line[LINE_MAX];
static unsigned int line_len;

/* ---- Output ----------------------------------------------------------- */

void st_result(const char *id, const char *verdict, const char *fmt, ...)
{
    va_list args;
    printf("TEST %s RESULT %s ", id, verdict);
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

void st_action(const char *fmt, ...)
{
    va_list args;
    printf("ACTION: ");
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

void st_ask(const char *fmt, ...)
{
    va_list args;
    printf("ASK: ");
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

void st_log(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}

/* ---- Display ---------------------------------------------------------- */

static st_screen_t screen_mode = ST_SCREEN_TEXT;
static uint16_t screen_colour;
static uint16_t feedback_colour;
static char text[ST_TEXT_LINES][TEXT_CHARS + 1U];
static uint64_t strip_sent[DISPLAY_STRIPS];
/* When the strip that was last sent had been rendered. Only one strip is
 * in flight at a time, so the latest render belongs to the next send.
 */
static uint64_t strip_rendered[DISPLAY_STRIPS];
static uint64_t last_render_us;
static uint32_t frames_drawn;
static uint32_t anim_phase;

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    static const uint16_t palette[] = {
        GFX_RED, GFX_GREEN, GFX_BLUE, GFX_YELLOW, GFX_CYAN, GFX_WHITE,
        GFX_GREY, GFX_BLACK
    };
    gfx_strip_t strip = {pixels, y0, rows};
    (void)ctx;
    last_render_us = time_us_64();

    switch (screen_mode) {
    case ST_SCREEN_SOLID:
        gfx_fill(&strip, screen_colour);
        return;
    case ST_SCREEN_BARS:
        for (int bar = 0; bar < 8; ++bar) {
            gfx_rect(&strip, bar * 30, 0, 30, (int)DISPLAY_HEIGHT,
                     palette[bar]);
        }
        gfx_rect(&strip, 0, 96, (int)DISPLAY_WIDTH, 40, GFX_BLACK);
        gfx_text(&strip, 6, 104, text[0], GFX_WHITE, 3);
        return;
    case ST_SCREEN_ANIM: {
        uint32_t index = ((uint32_t)y0 / DISPLAY_STRIP_ROWS + anim_phase) % 6U;
        gfx_fill(&strip, palette[index]);
        break;
    }
    default:
        gfx_fill(&strip, GFX_BLACK);
        for (unsigned int i = 0U; i < ST_TEXT_LINES; ++i) {
            gfx_text(&strip, 4, 4 + (int)i * 24, text[i],
                     (i == 0U) ? GFX_YELLOW : GFX_WHITE, 2);
        }
        break;
    }
    if (feedback_colour != GFX_BLACK) {
        gfx_rect(&strip, 20, (int)(ST_FEEDBACK_STRIP * DISPLAY_STRIP_ROWS),
                 200, (int)DISPLAY_STRIP_ROWS, feedback_colour);
    }
}

static void on_strip_sent(uint16_t strip, uint64_t now_us, void *ctx)
{
    (void)ctx;
    if (strip < DISPLAY_STRIPS) {
        strip_sent[strip] = now_us;
        strip_rendered[strip] = last_render_us;
    }
    if (strip == (DISPLAY_STRIPS - 1U)) {
        ++frames_drawn;
        ++anim_phase;
    }
}

void st_screen(st_screen_t mode, uint16_t colour)
{
    screen_mode = mode;
    screen_colour = colour;
    st_redraw();
}

void st_text(unsigned int index, const char *fmt, ...)
{
    va_list args;
    if (index >= ST_TEXT_LINES) {
        return;
    }
    va_start(args, fmt);
    vsnprintf(text[index], sizeof(text[index]), fmt, args);
    va_end(args);
    display_invalidate_rows((uint16_t)(4U + index * 24U), 16U);
    if ((index == 0U) && (screen_mode == ST_SCREEN_BARS)) {
        display_invalidate_rows(96U, 40U);
    }
}

void st_clear_text(void)
{
    memset(text, 0, sizeof(text));
    st_redraw();
}

void st_redraw(void)
{
    display_invalidate(DISPLAY_ALL_STRIPS);
}

void st_feedback(uint16_t colour)
{
    feedback_colour = colour;
    display_invalidate_urgent(1U << ST_FEEDBACK_STRIP);
}

uint64_t st_strip_shown_us(unsigned int strip, uint64_t since_us)
{
    if ((strip >= DISPLAY_STRIPS) || (strip_rendered[strip] < since_us)) {
        return 0U;
    }
    return strip_sent[strip];
}

uint32_t st_frames_drawn(void)
{
    return frames_drawn;
}

/* ---- Helpers ---------------------------------------------------------- */

uint32_t st_ms(uint64_t from_us, uint64_t to_us)
{
    return (to_us > from_us) ? (uint32_t)((to_us - from_us) / 1000U) : 0U;
}

bool st_line_is(const char *text_line, const char *word)
{
    while ((*text_line != '\0') && (*word != '\0')) {
        if (tolower((unsigned char)*text_line) != *word) {
            return false;
        }
        ++text_line;
        ++word;
    }
    return (*text_line == '\0') && (*word == '\0');
}

void st_drain_radar(void)
{
    ld2450_report_t report;
    while (radar_next_report(&report, NULL)) {
    }
}

void st_attach_servos(void)
{
    if (st_session.pan_known && !servo_attached(SERVO_PAN)) {
        servo_attach(SERVO_PAN, st_session.pan_pin, &st_session.pan_cal);
    }
    if (SERVO_TILT_ENABLED && st_session.tilt_known
        && !servo_attached(SERVO_TILT)) {
        servo_attach(SERVO_TILT, st_session.tilt_pin, &st_session.tilt_cal);
        servo_set_target(SERVO_TILT, SERVO_TILT_HOLD_DDEG);
    }
}

void st_centre_servos(void)
{
    if (servo_attached(SERVO_PAN)) {
        servo_set_target(SERVO_PAN, 0);
    }
    if (servo_attached(SERVO_TILT)) {
        servo_set_target(SERVO_TILT, SERVO_TILT_HOLD_DDEG);
    }
}

/* ---- Menu ------------------------------------------------------------- */

static void print_menu(void)
{
    puts("\nLOCKINA self-test. Type an ID and Enter:");
    for (unsigned int i = 0U; i < TEST_COUNT; ++i) {
        printf("  %-3s %s\n", tests[i]->id, tests[i]->title);
    }
    puts("  status  module counters    stop  abort the running test");
    puts("  gesture live gesture monitor; A clears counts, B finishes");
    puts("  trim N  move the pan centre by N us (-50..50) and hold it");
    puts("  pan N   turn pan to N degrees from centre (-45..45)");
    puts("  tilt N  step the tilt hold pulse by N us (-50..50, lower = up)");
    puts("  limp    stop the pulses to both servos");
    printf("Servo session: pan GP%u sign %+d%s; tilt GP%u %s\n",
           st_session.pan_pin, (int)st_session.pan_cal.sign,
           st_session.pan_known ? "" : " (not identified, run s7)",
           st_session.tilt_pin,
           SERVO_TILT_ENABLED ? "enabled" : "disabled (never driven)");
}

static void print_status(void)
{
    radar_stats_t r = radar_stats();
    link_stats_t l = link_stats();
    health_stats_t h = health_stats();
    gesture_stats_t g = gesture_stats();
    display_stats_t d = display_stats();
    event_stats_t e = events_stats();

    printf("STATUS radar fps=%" PRIu32 " frames=%" PRIu32 " bad=%" PRIu32
           " ovf=%" PRIu32 " | link %s hb=%" PRIu32 " crc=%" PRIu32
           " skipped=%" PRIu32 " | gesture %s n=%" PRIu32 " | display %"
           PRIu32 " frames | events drop=%" PRIu32 " | loop_max=%" PRIu32
           "us late=%s\n", r.fps, r.frames, r.bad_frames, r.overflow_bytes,
           link_up() ? "UP" : "down", l.ll.heartbeats_rx, l.bad_crc,
           l.skipped_bytes, g.present ? "ok" : "missing", g.gestures,
           d.frames, e.dropped, h.loop_max_us,
           (h.last_late != NULL) ? h.last_late : "-");
}

/* "trim <us>": moves the pan centre by a signed number of microseconds
 * (at most 50 per step, centre kept within 1200-1800 us) and holds the
 * servo there, so the person can line the screen up with the user.
 */
static void trim_pan(const char *arg)
{
    char *end = NULL;
    long delta = strtol(arg, &end, 10);

    if ((end == arg) || (delta < -50) || (delta > 50)) {
        puts("trim: give a step from -50 to 50 us, e.g. 'trim -20'.");
        return;
    }
    if (!st_session.pan_known) {
        puts("trim: pan servo not identified yet (run s7).");
        return;
    }
    int32_t centre = st_session.pan_cal.centre_us + (int32_t)delta;
    if ((centre < 1200) || (centre > 1800)) {
        puts("trim: centre would leave 1200-1800 us; not moved.");
        return;
    }
    st_session.pan_cal.centre_us = centre;
    /* Re-attaching starts the ramp at 0 ddeg, i.e. the new centre. */
    servo_attach(SERVO_PAN, st_session.pan_pin, &st_session.pan_cal);
    printf("TRIM pan centre_us=%" PRId32 " (put SERVO_PAN_CENTRE_US %" PRId32
           " in lockina_config.h when it faces the user)\n", centre, centre);
}

/* "pan N": turn pan to N whole degrees from the calibrated centre, at
 * the normal ramp speed, clamped to the pan limit.
 */
static void move_pan(const char *arg)
{
    char *end = NULL;
    long degrees = strtol(arg, &end, 10);

    if ((end == arg) || (degrees < -45) || (degrees > 45)) {
        puts("pan: give whole degrees from -45 to 45, e.g. 'pan 10'.");
        return;
    }
    if (!st_session.pan_known) {
        puts("pan: pan servo not identified yet (run s7).");
        return;
    }
    if (!servo_attached(SERVO_PAN)) {
        servo_attach(SERVO_PAN, st_session.pan_pin, &st_session.pan_cal);
    }
    servo_set_target(SERVO_PAN, (int32_t)degrees * 10);
    printf("PAN target %ld deg from centre %" PRId32 " us\n", degrees,
           st_session.pan_cal.centre_us);
}

/* "tilt N": manual tilt positioning, even while tilt is disabled for the
 * tests. Moves the tilt hold position by N us (at most 50 per step,
 * 1200-1800 us) and holds it. On this servo a lower pulse tilts up.
 */
static int32_t tilt_us = SERVO_TILT_CENTRE_US;

static void step_tilt(const char *arg)
{
    char *end = NULL;
    long delta = strtol(arg, &end, 10);

    if ((end == arg) || (delta < -50) || (delta > 50)) {
        puts("tilt: give a step from -50 to 50 us, e.g. 'tilt -20' (up).");
        return;
    }
    int32_t next = tilt_us + (int32_t)delta;
    if ((next < 1200) || (next > 1800)) {
        puts("tilt: would leave 1200-1800 us; not moved.");
        return;
    }
    tilt_us = next;
    servo_cal_t cal = servo_default_cal(SERVO_TILT);
    cal.centre_us = tilt_us;
    cal.limit_ddeg = 0;  /* hold exactly this pulse */
    servo_attach(SERVO_TILT, SERVO_TILT_PIN, &cal);
    printf("TILT hold_us=%" PRId32 " (lower = up). Type 'limp' if it "
           "buzzes.\n", tilt_us);
}

static void start_test(const st_test_t *test, uint64_t now)
{
    printf("\n=== %s: %s ===\n", test->id, test->title);
    st_clear_text(); /* no text left over from the previous test */
    active = test;
    test->start(now);
}

static void end_test(void)
{
    if ((active != NULL) && (active->stop != NULL)) {
        active->stop();
    }
    active = NULL;
    st_screen(ST_SCREEN_TEXT, GFX_BLACK);
    st_feedback(GFX_BLACK);
    puts("Ready. Type an ID (help lists them).");
}

static void handle_line(const char *text_line, uint64_t now)
{
    if (text_line[0] == '\0') {
        return;
    }
    if (st_line_is(text_line, "stop")) {
        if (active != NULL) {
            printf("Aborted %s.\n", active->id);
            end_test();
        }
        return;
    }
    if (st_line_is(text_line, "status")) {
        print_status();
        return;
    }
    if (active != NULL) {
        if (active->on_line != NULL) {
            active->on_line(text_line, now);
        }
        return;
    }
    if (st_line_is(text_line, "help") || st_line_is(text_line, "h")) {
        print_menu();
        return;
    }
    if (st_line_is(text_line, "gesture")) {
        start_test(&st_gesture_live, now);
        return;
    }
    if (strncmp(text_line, "trim ", 5U) == 0) {
        trim_pan(text_line + 5);
        return;
    }
    if (strncmp(text_line, "pan ", 4U) == 0) {
        move_pan(text_line + 4);
        return;
    }
    if (strncmp(text_line, "tilt ", 5U) == 0) {
        step_tilt(text_line + 5);
        return;
    }
    if (st_line_is(text_line, "limp")) {
        servo_detach(SERVO_PAN);
        servo_detach(SERVO_TILT);
        puts("LIMP: pulses stopped on pan and tilt.");
        return;
    }
    for (unsigned int i = 0U; i < TEST_COUNT; ++i) {
        char id[4];
        snprintf(id, sizeof(id), "%c%c", (char)tolower(tests[i]->id[0]),
                 tests[i]->id[1]);
        if (st_line_is(text_line, id)) {
            start_test(tests[i], now);
            return;
        }
    }
    printf("Unknown command '%s'. Type help.\n", text_line);
}

static void read_console(uint64_t now)
{
    /* At most a few characters per loop so typing cannot stall it. */
    for (unsigned int n = 0U; n < 8U; ++n) {
        int ch = getchar_timeout_us(0U);
        if (ch == PICO_ERROR_TIMEOUT) {
            return;
        }
        if ((ch == '\r') || (ch == '\n')) {
            line[line_len] = '\0';
            handle_line(line, now);
            line_len = 0U;
        } else if ((line_len + 1U) < LINE_MAX) {
            line[line_len++] = (char)ch;
        }
    }
}

static void report_interrupted_soak(void)
{
    uint32_t marker = health_get_marker();
    if ((marker & 0xFFFF0000U) == ST_P8_MARKER) {
        st_result("P8", "FAIL", "reason=reset_during_soak moves_done=%"
                  PRIu32, marker & 0xFFFFU);
        health_set_marker(0U);
    }
}

int main(void)
{
    stdio_init_all();
    reset_info_t reset = health_boot();
    events_init();
    sleep_ms(2000U); /* boot only: lets the USB console attach */

    printf("\nLOCKINA self-test. Reset: %s, boots since power-on %" PRIu32
           ", watchdog resets %" PRIu32 "\n", health_reset_name(reset.reason),
           reset.boots, reset.watchdog_resets);
    health_print_unconfirmed();
    report_interrupted_soak();

    st_session.pan_known = (SERVO_PINS_CONFIRMED != 0);
    st_session.tilt_known = false; /* tilt is never driven when disabled */
    st_session.pan_pin = SERVO_PAN_PIN;
    st_session.tilt_pin = SERVO_TILT_PIN;
    st_session.pan_cal = servo_default_cal(SERVO_PAN);
    st_session.tilt_cal = servo_default_cal(SERVO_TILT);

    touch_init();
    buttons_init();
    radar_init();
    link_init();
    feedback_init();
    servo_init();
    bool gesture_ok = gesture_init();
    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, NULL);
    display_set_sent_hook(on_strip_sent, NULL);
    printf("Gesture sensor %s, display SPI %" PRIu32 " Hz, clk_sys %"
           PRIu32 " Hz\n", gesture_ok ? "found" : "NOT FOUND",
           display_stats().spi_hz, servo_stats().clk_sys_hz);
    st_text(0U, "LOCKINA self-test");
    st_text(1U, "type a test ID");
    st_redraw();
    health_start_watchdog();
    print_menu();
    puts("Ready.");

    uint64_t next_status = time_us_64() + IDLE_STATUS_US;
    for (;;) {
        uint64_t now = time_us_64();
        touch_poll(now);
        buttons_poll(now);
        radar_poll(now);
        link_poll(now);
        gesture_poll(now);
        servo_poll(now);
        feedback_poll(now);
        if ((screen_mode == ST_SCREEN_ANIM) && !display_busy()) {
            st_redraw();
        }
        display_poll(now);
        health_poll(now);
        read_console(now);

        event_t event;
        while (events_get(&event)) {
            if ((active != NULL) && (active->on_event != NULL)) {
                active->on_event(&event, now);
            } else if ((event.type == EV_LINK_UP)
                       || (event.type == EV_LINK_DOWN)
                       || (event.type == EV_RADAR_FAULT)
                       || (event.type == EV_RADAR_OK)) {
                printf("EVENT %s\n", event_name(event.type));
            }
        }
        if (active != NULL) {
            if (!active->uses_radar) {
                st_drain_radar();
            }
            if (active->step(now)) {
                end_test();
            }
        } else {
            st_drain_radar();
            if (now >= next_status) {
                next_status = now + IDLE_STATUS_US;
                print_status();
            }
        }
    }
}
