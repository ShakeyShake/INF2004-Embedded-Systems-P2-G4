#ifndef REACTION_PLAYER_H
#define REACTION_PLAYER_H

/* steps through a buzzer + led script - pure, no hardware, host tested */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t freq_hz;   /* 0 = silent */
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint16_t ms;
} reaction_step_t;

typedef struct {
    const reaction_step_t *steps;
    uint8_t  count;
    uint8_t  priority;   /* higher interrupts lower, equal restarts */
} reaction_script_t;

typedef enum {
    RP_IDLE = 0,
    RP_APPLY,    /* *step is new - push it to the hardware */
    RP_DONE      /* script just ended - silence and restore the idle colour */
} rp_result_t;

typedef struct {
    const reaction_script_t *script;
    uint8_t  index;
    bool     started;
    uint64_t step_end_us;
} reaction_player_t;

void reaction_player_init(reaction_player_t *player);

/* false if something more important is still playing */
bool reaction_player_start(reaction_player_t *player,
                           const reaction_script_t *script);

rp_result_t reaction_player_poll(reaction_player_t *player, uint64_t now_us,
                                 const reaction_step_t **step);

bool reaction_player_busy(const reaction_player_t *player);

#endif /* REACTION_PLAYER_H */
