#ifndef MOTION_PLAYER_H
#define MOTION_PLAYER_H

/* keyframe player for scripted pan moves - pure, host tested.
 * angles in ddeg from centre. the servo driver still clamps, this is not the safety net.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t  ddeg;
    uint16_t deg_per_s;
    uint16_t hold_ms;    /* after arriving */
} motion_key_t;

typedef struct {
    const motion_key_t *keys;
    uint8_t count;
} motion_script_t;

typedef enum {
    MP_IDLE = 0,
    MP_MOVE,     /* *key is the next target - set speed then target */
    MP_DONE
} mp_result_t;

typedef struct {
    const motion_script_t *script;
    uint8_t  index;
    bool     sent;
    bool     holding;
    uint64_t hold_end_us;
} motion_player_t;

void motion_player_init(motion_player_t *player);
void motion_player_start(motion_player_t *player,
                         const motion_script_t *script);
void motion_player_stop(motion_player_t *player);

/* servo_moving = the driver's ramp is still running */
mp_result_t motion_player_poll(motion_player_t *player, uint64_t now_us,
                               bool servo_moving, const motion_key_t **key);

bool motion_player_busy(const motion_player_t *player);

#endif /* MOTION_PLAYER_H */
