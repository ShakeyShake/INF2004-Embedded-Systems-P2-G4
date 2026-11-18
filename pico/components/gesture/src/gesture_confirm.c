#include <string.h>
#include "gesture_confirm.h"

void gesture_confirm_init(gesture_confirm_t *gc,
                          const gesture_confirm_cfg_t *cfg)
{
    memset(gc, 0, sizeof(*gc));
    gc->cfg = *cfg;
    if (gc->cfg.count == 0U) {
        gc->cfg.count = 1U;
    }
}

static void clear_run(gesture_confirm_t *gc)
{
    gc->dir = 0;
    gc->run = 0U;
}

gesture_confirm_result_t gesture_confirm_feed(gesture_confirm_t *gc,
                                              int32_t dir, bool head_busy,
                                              uint64_t now_us)
{
    dir = (dir < 0) ? -1 : 1;
    ++gc->seen;
    if (head_busy) {
        ++gc->head_busy;
        clear_run(gc);
        return GC_HEAD_BUSY;
    }
    uint64_t since = now_us - gc->last_us;
    bool same = (gc->run > 0U) && (dir == gc->dir);
    if (same && (since < gc->cfg.min_gap_us)) {
        ++gc->duplicates;
        return GC_DUPLICATE;
    }
    if (same && (since > gc->cfg.window_us)) {
        ++gc->expired;
        same = false;
    } else if ((gc->run > 0U) && !same) {
        ++gc->expired;    /* other direction ended the run */
    } else {
        /* continuing, or no run yet */
    }
    if (same) {
        ++gc->run;
    } else {
        gc->dir = dir;
        gc->run = 1U;
    }
    gc->last_us = now_us;
    if (gc->run >= gc->cfg.count) {
        ++gc->fired;
        clear_run(gc);
        return GC_FIRE;
    }
    return GC_COUNTED;
}

const char *gesture_confirm_result_name(gesture_confirm_result_t result)
{
    switch (result) {
    case GC_COUNTED:   return "counted";
    case GC_FIRE:      return "turn";
    case GC_DUPLICATE: return "duplicate";
    case GC_HEAD_BUSY: return "head_busy";
    default:           return "?";
    }
}
