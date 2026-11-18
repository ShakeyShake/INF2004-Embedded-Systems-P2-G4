#ifndef GESTURE_CONFIRM_H
#define GESTURE_CONFIRM_H

/* Decides when left/right gestures turn the head. Pure logic, no SDK,
 * so the host tests cover it (pico/tests/test_gesture_confirm.c).
 *
 * The GR10-30 also fires on ordinary movement at the desk, so one
 * gesture is not enough: `count` gestures the same way, each within
 * `window_us` of the one before, are needed.
 *  - A gesture while the head is moving or settling is ignored and
 *    clears the run: the sensor sits beside the head, so it may be the
 *    head itself, and it must not count toward the next turn.
 *  - A same-way gesture less than `min_gap_us` after the last counted
 *    one is a duplicate report of the same hand movement: ignored, not
 *    counted (0 turns this off).
 *  - The other direction starts a new run.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t count;      /* gestures needed, >= 1 */
    uint64_t window_us;  /* max time between counted gestures */
    uint64_t min_gap_us; /* closer than this = duplicate; 0 = off */
} gesture_confirm_cfg_t;

typedef enum {
    GC_COUNTED,    /* counted, run not complete yet */
    GC_FIRE,       /* run complete: turn the head; run cleared */
    GC_DUPLICATE,  /* same way within min_gap_us: not counted */
    GC_HEAD_BUSY   /* head moving or settling: run cleared */
} gesture_confirm_result_t;

typedef struct {
    gesture_confirm_cfg_t cfg;
    int32_t dir;          /* -1, +1, 0 = no run */
    uint32_t run;         /* gestures counted in this run */
    uint64_t last_us;     /* last counted gesture */
    /* Totals since init, printed in the SUMMARY line. */
    uint32_t seen;
    uint32_t fired;
    uint32_t duplicates;
    uint32_t head_busy;
    uint32_t expired;     /* runs that timed out before completing */
} gesture_confirm_t;

void gesture_confirm_init(gesture_confirm_t *gc,
                          const gesture_confirm_cfg_t *cfg);
/* dir: -1 or +1 (any other value is treated as +1). */
gesture_confirm_result_t gesture_confirm_feed(gesture_confirm_t *gc,
                                              int32_t dir, bool head_busy,
                                              uint64_t now_us);
const char *gesture_confirm_result_name(gesture_confirm_result_t result);

#endif
