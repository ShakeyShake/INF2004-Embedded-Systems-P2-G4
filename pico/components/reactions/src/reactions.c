#include <stddef.h>

#include "feedback.h"
#include "health.h"
#include "motion.h"
#include "reaction_player.h"
#include "reactions.h"

/* {freq_hz, r, g, b, ms}. colours get scaled down by RGB_LED_BRIGHTNESS */
static const reaction_step_t greet_steps[] = {
    {1047U, 0U, 180U, 255U, 90U}, {1319U, 0U, 180U, 255U, 90U},
    {1568U, 0U, 180U, 255U, 140U}, {0U, 0U, 0U, 0U, 60U}
};
static const reaction_step_t level_up_steps[] = {
    {1047U, 255U, 200U, 0U, 100U}, {1319U, 0U, 255U, 80U, 100U},
    {1568U, 255U, 200U, 0U, 100U}, {2093U, 0U, 255U, 80U, 250U},
    {0U, 255U, 200U, 0U, 150U}, {2093U, 255U, 255U, 255U, 120U}
};
static const reaction_step_t cue_steps[] = {
    {1760U, 255U, 255U, 255U, 80U}, {0U, 0U, 0U, 0U, 80U},
    {1760U, 255U, 255U, 255U, 80U}
};
static const reaction_step_t away_steps[] = {
    {880U, 255U, 80U, 0U, 180U}, {659U, 255U, 40U, 0U, 260U},
    {0U, 255U, 0U, 0U, 300U}
};
static const reaction_step_t return_prompt_steps[] = {
    {1319U, 0U, 120U, 255U, 70U}, {0U, 0U, 0U, 0U, 70U},
    {1319U, 0U, 120U, 255U, 70U}
};
static const reaction_step_t resume_steps[] = {
    {988U, 0U, 255U, 0U, 80U}, {1319U, 0U, 255U, 0U, 120U}
};
static const reaction_step_t session_end_steps[] = {
    {1568U, 128U, 0U, 255U, 120U}, {1319U, 128U, 0U, 255U, 120U},
    {1047U, 128U, 0U, 255U, 120U}, {784U, 128U, 0U, 255U, 250U}
};
static const reaction_step_t happy_steps[] = {
    {1568U, 255U, 180U, 0U, 70U}, {1976U, 255U, 220U, 0U, 70U},
    {2349U, 255U, 180U, 0U, 120U}
};
static const reaction_step_t neutral_steps[] = {
    {1175U, 90U, 200U, 90U, 120U}
};
/* low and soft on purpose - an upset student doesn't need a shrill beep */
static const reaction_step_t upset_steps[] = {
    {523U, 120U, 60U, 255U, 220U}, {440U, 90U, 40U, 200U, 320U}
};
static const reaction_step_t error_steps[] = {
    {800U, 255U, 0U, 0U, 150U}, {0U, 0U, 0U, 0U, 60U},
    {500U, 255U, 0U, 0U, 300U}
};

#define SCRIPT(steps, prio) \
    {(steps), (uint8_t)(sizeof(steps) / sizeof((steps)[0])), (prio)}

/* away / session end beat level-up - state changes matter more than celebrations */
static const reaction_script_t scripts[REACT_COUNT] = {
    [REACT_GREET] = SCRIPT(greet_steps, 2U),
    [REACT_LEVEL_UP] = SCRIPT(level_up_steps, 3U),
    [REACT_CUE] = SCRIPT(cue_steps, 2U),
    [REACT_AWAY] = SCRIPT(away_steps, 4U),
    [REACT_RETURN_PROMPT] = SCRIPT(return_prompt_steps, 2U),
    [REACT_RESUME] = SCRIPT(resume_steps, 2U),
    [REACT_SESSION_END] = SCRIPT(session_end_steps, 4U),
    [REACT_HAPPY] = SCRIPT(happy_steps, 1U),
    [REACT_NEUTRAL] = SCRIPT(neutral_steps, 1U),
    [REACT_UPSET] = SCRIPT(upset_steps, 1U),
    [REACT_ERROR] = SCRIPT(error_steps, 5U),
};

static const motion_id_t moves[REACT_COUNT] = {
    [REACT_GREET] = MOVE_GREET,
    [REACT_LEVEL_UP] = MOVE_LEVEL_UP,
    [REACT_CUE] = MOVE_CUE,
    [REACT_AWAY] = MOVE_NONE,
    [REACT_RETURN_PROMPT] = MOVE_NONE,
    [REACT_RESUME] = MOVE_NONE,
    [REACT_SESSION_END] = MOVE_CENTRE,
    [REACT_HAPPY] = MOVE_HAPPY,
    [REACT_NEUTRAL] = MOVE_NEUTRAL,
    [REACT_UPSET] = MOVE_UPSET,
    [REACT_ERROR] = MOVE_NONE,
};

static const char *const names[REACT_COUNT] = {
    "greet", "level_up", "cue", "away", "return_prompt", "resume",
    "session_end", "happy", "neutral", "upset", "error"
};

static reaction_player_t player;
static uint8_t idle_r;
static uint8_t idle_g;
static uint8_t idle_b;
static int health_id = -1;

void reactions_init(void)
{
    reaction_player_init(&player);
    health_id = health_register("reactions");
}

bool reactions_play(reaction_id_t id)
{
    if ((unsigned int)id >= (unsigned int)REACT_COUNT) {
        return false;
    }
    if (!reaction_player_start(&player, &scripts[id])) {
        return false;
    }
    if (moves[id] != MOVE_NONE) {
        /* blocked moves (NFR16) just don't happen, the sound still plays */
        (void)motion_play(moves[id]);
    }
    return true;
}

void reactions_set_idle_colour(uint8_t r, uint8_t g, uint8_t b)
{
    idle_r = r;
    idle_g = g;
    idle_b = b;
    if (!reaction_player_busy(&player)) {
        feedback_leds(r, g, b);
    }
}

bool reactions_busy(void)
{
    return reaction_player_busy(&player);
}

void reactions_poll(uint64_t now_us)
{
    health_checkin(health_id, now_us);
    const reaction_step_t *step = NULL;
    rp_result_t result = reaction_player_poll(&player, now_us, &step);
    if (result == RP_APPLY) {
        feedback_tone_hz(step->freq_hz);
        feedback_leds(step->r, step->g, step->b);
    } else if (result == RP_DONE) {
        feedback_tone_hz(0U);
        feedback_leds(idle_r, idle_g, idle_b);
    } else {
        /* barr-c wants the final else */
    }
}

const char *reaction_name(reaction_id_t id)
{
    return ((unsigned int)id < (unsigned int)REACT_COUNT) ? names[id] : "?";
}
