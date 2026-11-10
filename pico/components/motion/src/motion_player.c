#include <stddef.h>

#include "motion_player.h"

void motion_player_init(motion_player_t *player)
{
    motion_player_stop(player);
}

void motion_player_stop(motion_player_t *player)
{
    player->script = NULL;
    player->index = 0U;
    player->sent = false;
    player->holding = false;
    player->hold_end_us = 0U;
}

void motion_player_start(motion_player_t *player,
                         const motion_script_t *script)
{
    motion_player_stop(player);
    if ((script != NULL) && (script->count > 0U)) {
        player->script = script;
    }
}

bool motion_player_busy(const motion_player_t *player)
{
    return player->script != NULL;
}

mp_result_t motion_player_poll(motion_player_t *player, uint64_t now_us,
                               bool servo_moving, const motion_key_t **key)
{
    if (player->script == NULL) {
        return MP_IDLE;
    }
    if (!player->sent) {
        player->sent = true;
        player->holding = false;
        *key = &player->script->keys[player->index];
        return MP_MOVE;
    }
    if (servo_moving) {
        return MP_IDLE;
    }
    if (!player->holding) {
        player->holding = true;
        player->hold_end_us = now_us
            + ((uint64_t)player->script->keys[player->index].hold_ms * 1000U);
        return MP_IDLE;
    }
    if (now_us < player->hold_end_us) {
        return MP_IDLE;
    }
    ++player->index;
    if (player->index >= player->script->count) {
        player->script = NULL;
        return MP_DONE;
    }
    player->holding = false;
    *key = &player->script->keys[player->index];
    return MP_MOVE;
}
