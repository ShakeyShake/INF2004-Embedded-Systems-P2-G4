#ifndef MOTION_H
#define MOTION_H

/* single owner of the pan servo: radar tracking + scripted reaction moves (FR21).
 * tracking wins - a tracking move cancels whatever reaction is playing.
 * reaction keyframes are offsets from the tracked heading, so a wiggle happens
 * wherever the head is pointing instead of snapping back to centre first.
 * pan only - tilt is disabled in config.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MOVE_NONE = 0,
    MOVE_GREET,
    MOVE_HAPPY,
    MOVE_NEUTRAL,
    MOVE_UPSET,
    MOVE_LEVEL_UP,
    MOVE_CUE,
    MOVE_CENTRE,
    MOVE_COUNT
} motion_id_t;

/* after servo_init + servo_attach(SERVO_PAN, ...) */
void motion_init(void);

/* false if moves are blocked or the id is unknown */
bool motion_play(motion_id_t id);

/* tracking target in ddeg from centre. cancels any reaction. false if blocked (NFR16) */
bool motion_track_to(int32_t ddeg);

/* tracked heading - what tracker_decide should compare against, not servo_angle(),
 * which is off by the reaction offset mid-wiggle
 */
int32_t motion_heading(void);

/* NFR16 - control_task clears this in ABSENCE_PENDING, AWAY and RETURNED.
 * clearing aborts the script and glides back to the tracked heading
 */
void motion_set_allowed(bool allowed);
bool motion_allowed(void);

/* vision skips frames while this is true - send LL_MOTION on the edges */
bool motion_busy(void);

void motion_poll(uint64_t now_us);

const char *motion_name(motion_id_t id);

#endif /* MOTION_H */
