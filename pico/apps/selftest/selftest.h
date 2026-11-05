#ifndef SELFTEST_H
#define SELFTEST_H

/* LOCKINA self-test firmware: shared types and helpers.
 *
 * Every test is a small state machine run from the main loop: start()
 * once, then step() on every loop until it returns true. Tests never
 * block; they wait by checking time stamps. Results are printed as
 *   TEST <id> RESULT PASS|FAIL|MEASURED key=value ...
 * Lines starting with "ACTION:" ask the person at the desk to do
 * something; "ASK:" lines wait for a typed answer.
 */

#include <stdbool.h>
#include <stdint.h>
#include "event_queue.h"
#include "servo_math.h"

typedef struct {
    const char *id;
    const char *title;
    bool uses_radar;   /* true: the test pops radar reports itself */
    void (*start)(uint64_t now_us);
    bool (*step)(uint64_t now_us);
    void (*on_event)(const event_t *event, uint64_t now_us);
    void (*on_line)(const char *line, uint64_t now_us);
    void (*stop)(void); /* also called when a test is aborted */
} st_test_t;

/* Servo setup for this session: starts from lockina_config.h and is
 * replaced by the S7 results until the next reboot.
 */
typedef struct {
    bool pan_known;
    bool tilt_known;
    unsigned int pan_pin;
    unsigned int tilt_pin;
    servo_cal_t pan_cal;
    servo_cal_t tilt_cal;
} st_session_t;

extern st_session_t st_session;

/* ---- Output ----------------------------------------------------------- */
void st_result(const char *id, const char *verdict, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void st_action(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void st_ask(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void st_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* ---- Display ---------------------------------------------------------- */
typedef enum {
    ST_SCREEN_TEXT = 0,  /* black background, up to 8 text lines */
    ST_SCREEN_SOLID,     /* one colour */
    ST_SCREEN_BARS,      /* colour bars plus text: a corruption check */
    ST_SCREEN_ANIM       /* changes every frame: continuous redraws */
} st_screen_t;

#define ST_TEXT_LINES   8U
#define ST_FEEDBACK_STRIP 10U  /* rows 200-219: touch feedback box */

void st_screen(st_screen_t mode, uint16_t colour);
void st_text(unsigned int line, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void st_clear_text(void);
/* Redraws the whole screen (one full frame). */
void st_redraw(void);
/* Changes the feedback box colour and sends its strip first. */
void st_feedback(uint16_t colour);
/* Time the strip finished sending, if that copy was rendered at or after
 * since_us (so it shows any change made since then); otherwise 0.
 */
uint64_t st_strip_shown_us(unsigned int strip, uint64_t since_us);
uint32_t st_frames_drawn(void);

/* ---- Small helpers ---------------------------------------------------- */
uint32_t st_ms(uint64_t from_us, uint64_t to_us);
bool st_line_is(const char *line, const char *word);
/* Runs the radar report queue empty, discarding reports. */
void st_drain_radar(void);
/* Servo helpers that use the session setup. */
void st_attach_servos(void);
void st_centre_servos(void);

/* ---- Tests ------------------------------------------------------------ */
extern const st_test_t st_s1, st_s2, st_s3, st_s4, st_s5, st_s6, st_s7,
    st_s8;
extern const st_test_t st_gesture_live;
extern const st_test_t st_p1, st_p2, st_p3, st_p4, st_p5, st_p6, st_p7,
    st_p8;

/* Value of health marker while P8 runs: high half 'P8', low half moves. */
#define ST_P8_MARKER 0x50380000U

#endif
