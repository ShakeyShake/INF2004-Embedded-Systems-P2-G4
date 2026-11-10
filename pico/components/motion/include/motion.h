#ifndef MOTION_H
#define MOTION_H

/* scripted pan moves for reactions (FR21). pan only - tilt is disabled in config.
 * fights the base demo tracker for the same servo - an app uses one or the other.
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

/* NFR16 - control_task clears this in ABSENCE_PENDING, AWAY and RETURNED.
 * clearing aborts the script and glides back to centre
 */
void motion_set_allowed(bool allowed);
bool motion_allowed(void);

/* vision skips frames while this is true - send LL_MOTION on the edges */
bool motion_busy(void);

void motion_poll(uint64_t now_us);

const char *motion_name(motion_id_t id);

#endif /* MOTION_H */
