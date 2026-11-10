#include <stddef.h>

#include "reaction_player.h"

void reaction_player_init(reaction_player_t *player)
{
    player->script = NULL;
    player->index = 0U;
    player->started = false;
    player->step_end_us = 0U;
}

bool reaction_player_busy(const reaction_player_t *player)
{
    return player->script != NULL;
}

bool reaction_player_start(reaction_player_t *player,
                           const reaction_script_t *script)
{
    if ((script == NULL) || (script->count == 0U)) {
        return false;
    }
    if ((player->script != NULL)
        && (player->script->priority > script->priority)) {
        return false;
    }
    player->script = script;
    player->index = 0U;
    player->started = false;
    return true;
}

rp_result_t reaction_player_poll(reaction_player_t *player, uint64_t now_us,
                                 const reaction_step_t **step)
{
    if (player->script == NULL) {
        return RP_IDLE;
    }
    if (!player->started) {
        player->started = true;
        player->step_end_us = now_us
            + ((uint64_t)player->script->steps[0].ms * 1000U);
        *step = &player->script->steps[0];
        return RP_APPLY;
    }
    if (now_us < player->step_end_us) {
        return RP_IDLE;
    }
    ++player->index;
    if (player->index >= player->script->count) {
        player->script = NULL;
        return RP_DONE;
    }
    /* chain from the planned end, not now - a late poll shouldn't stretch the tune */
    player->step_end_us +=
        (uint64_t)player->script->steps[player->index].ms * 1000U;
    *step = &player->script->steps[player->index];
    return RP_APPLY;
}
