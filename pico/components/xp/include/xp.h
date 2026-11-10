#ifndef XP_H
#define XP_H

/* xp and level - pure integer, no hardware.
 * only confirmed study time goes in. provisional time is control_task's problem.
 * xp is rounded down on the session total, not per chunk, so 59 s + 1 s = 1 xp.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    XP_EVT_NONE     = 0x00U,
    XP_EVT_GAINED   = 0x01U,
    XP_EVT_LEVEL_UP = 0x02U,
    XP_EVT_CUE      = 0x04U,   /* every XP_CUE_EVERY_XP xp within a session */
    XP_EVT_SAVE_DUE = 0x08U,   /* every PERSIST_SAVE_EVERY_XP xp within a session */
    XP_EVT_CAPPED   = 0x10U    /* hit XP_MAX - stays there, never wraps */
} xp_event_t;

typedef struct {
    uint32_t xp;               /* lifetime total */
    uint32_t total_study_s;    /* lifetime confirmed seconds, saturating */
    uint32_t sessions;
    bool     in_session;
    uint64_t session_us;       /* confirmed time this session */
    uint32_t session_xp;       /* xp earned from session_us, before the cap */
    uint32_t counted_s;        /* session seconds already added to total_study_s */
} xp_state_t;

void xp_init(xp_state_t *state, uint32_t xp, uint32_t total_study_s,
             uint32_t sessions);
void xp_session_start(xp_state_t *state);

/* returns xp_event_t bits */
uint32_t xp_add_confirmed_us(xp_state_t *state, uint64_t delta_us);

/* drops the part-minute left over - the only time study is ever lost */
void xp_session_end(xp_state_t *state);

uint32_t xp_level(uint32_t xp);          /* starts at 1 */
uint32_t xp_into_level(uint32_t xp);     /* 0 .. XP_PER_LEVEL - 1 */

#endif /* XP_H */
