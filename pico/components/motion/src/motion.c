#include <stddef.h>

#include "health.h"
#include "lockina_config.h"
#include "motion.h"
#include "motion_player.h"
#include "servo.h"

/* keep everything well inside SERVO_PAN_LIMIT_DDEG - the head has cables on it */
static const motion_key_t greet_keys[] = {
    {100, 60U, 150U}, {-100, 60U, 150U}, {0, 60U, 0U}
};
static const motion_key_t happy_keys[] = {
    {80, 120U, 0U}, {-80, 120U, 0U}, {80, 120U, 0U}, {-80, 120U, 0U},
    {0, 120U, 0U}
};
static const motion_key_t neutral_keys[] = {
    {50, 20U, 300U}, {0, 20U, 0U}
};
/* slow turn away and back - reads as sulking, fast reads as a glitch */
static const motion_key_t upset_keys[] = {
    {-120, 25U, 600U}, {0, 25U, 0U}
};
static const motion_key_t level_up_keys[] = {
    {150, 90U, 0U}, {-150, 90U, 0U}, {150, 90U, 0U}, {-150, 90U, 0U},
    {0, 90U, 0U}
};
static const motion_key_t cue_keys[] = {
    {60, 60U, 100U}, {0, 60U, 0U}
};
/* "centre" = back to the tracked heading, keys are offsets from it */
static const motion_key_t centre_keys[] = {
    {0, 40U, 0U}
};

#define SCRIPT(keys) {(keys), (uint8_t)(sizeof(keys) / sizeof((keys)[0]))}

static const motion_script_t scripts[MOVE_COUNT] = {
    [MOVE_NONE] = {NULL, 0U},
    [MOVE_GREET] = SCRIPT(greet_keys),
    [MOVE_HAPPY] = SCRIPT(happy_keys),
    [MOVE_NEUTRAL] = SCRIPT(neutral_keys),
    [MOVE_UPSET] = SCRIPT(upset_keys),
    [MOVE_LEVEL_UP] = SCRIPT(level_up_keys),
    [MOVE_CUE] = SCRIPT(cue_keys),
    [MOVE_CENTRE] = SCRIPT(centre_keys),
};

static int32_t servo_clamp_ddeg_pan(int32_t ddeg)
{
    servo_cal_t cal = servo_default_cal(SERVO_PAN);
    return servo_clamp_ddeg(&cal, ddeg);
}

static const char *const names[MOVE_COUNT] = {
    "none", "greet", "happy", "neutral", "upset", "level_up", "cue", "centre"
};

static motion_player_t player;
static bool allowed = true;
static int32_t heading_ddeg;
static int health_id = -1;

void motion_init(void)
{
    motion_player_init(&player);
    allowed = true;
    heading_ddeg = 0;
    health_id = health_register("motion");
}

bool motion_play(motion_id_t id)
{
    if (!allowed || ((unsigned int)id >= (unsigned int)MOVE_COUNT)
        || (scripts[id].count == 0U) || !servo_attached(SERVO_PAN)) {
        return false;
    }
    motion_player_start(&player, &scripts[id]);
    return true;
}

void motion_set_allowed(bool allow)
{
    if (allowed && !allow) {
        motion_player_stop(&player);
        servo_set_speed(SERVO_PAN, 40);
        servo_set_target(SERVO_PAN, heading_ddeg);
    }
    allowed = allow;
}

bool motion_track_to(int32_t ddeg)
{
    if (!allowed || !servo_attached(SERVO_PAN)) {
        return false;
    }
    motion_player_stop(&player);
    heading_ddeg = servo_clamp_ddeg_pan(ddeg);
    servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    servo_set_target(SERVO_PAN, heading_ddeg);
    return true;
}

int32_t motion_heading(void)
{
    return heading_ddeg;
}

bool motion_allowed(void)
{
    return allowed;
}

bool motion_busy(void)
{
    return motion_player_busy(&player) || servo_moving(SERVO_PAN);
}

void motion_poll(uint64_t now_us)
{
    health_checkin(health_id, now_us);
    const motion_key_t *key = NULL;
    mp_result_t result = motion_player_poll(&player, now_us,
                                            servo_moving(SERVO_PAN), &key);
    if (result == MP_MOVE) {
        servo_set_speed(SERVO_PAN, (int32_t)key->deg_per_s);
        servo_set_target(SERVO_PAN, heading_ddeg + (int32_t)key->ddeg);
    } else if (result == MP_DONE) {
        servo_set_speed(SERVO_PAN, SERVO_MAX_DEG_PER_S);
    } else {
        /* barr-c wants the final else */
    }
}

const char *motion_name(motion_id_t id)
{
    return ((unsigned int)id < (unsigned int)MOVE_COUNT) ? names[id] : "?";
}
