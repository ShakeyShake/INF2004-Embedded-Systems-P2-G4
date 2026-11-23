#include <stddef.h>

#include "lockina_config.h"
#include "xp.h"
#include "lockina_progress.h"
_Static_assert(XP_PER_LEVEL == LL_XP_PER_LEVEL, "Pico and XIAO level rules differ");

void xp_init(xp_state_t *state, uint32_t xp, uint32_t total_study_s,
             uint32_t sessions)
{
    /* corrupt or hand-edited record - clamp instead of trusting it */
    state->xp = (xp > XP_MAX) ? XP_MAX : xp;
    state->total_study_s = total_study_s;
    state->sessions = sessions;
    state->in_session = false;
    state->session_us = 0U;
    state->session_xp = 0U;
    state->counted_s = 0U;
}

void xp_session_start(xp_state_t *state)
{
    state->in_session = true;
    state->session_us = 0U;
    state->session_xp = 0U;
    state->counted_s = 0U;
    if (state->sessions < UINT32_MAX) {
        ++state->sessions;
    }
}

uint32_t xp_level(uint32_t xp)
{
    return (xp / XP_PER_LEVEL) + 1U;
}

uint32_t xp_into_level(uint32_t xp)
{
    return xp % XP_PER_LEVEL;
}

static bool crossed(uint32_t before, uint32_t after, uint32_t every)
{
    return (every != 0U) && ((after / every) > (before / every));
}

uint32_t xp_add_confirmed_us(xp_state_t *state, uint64_t delta_us)
{
    uint32_t events = XP_EVT_NONE;

    if (!state->in_session || (delta_us == 0U)) {
        return events;
    }

    state->session_us += delta_us;

    uint32_t session_s = (uint32_t)(state->session_us / 1000000ULL);
    uint32_t new_s = session_s - state->counted_s;
    state->counted_s = session_s;
    state->total_study_s = (state->total_study_s > (UINT32_MAX - new_s))
        ? UINT32_MAX : (state->total_study_s + new_s);

    uint32_t before = state->session_xp;
    uint32_t after = (uint32_t)(state->session_us / XP_US_PER_POINT);
    if (after == before) {
        return events;
    }
    state->session_xp = after;

    /* cue and save cadence follow session xp, so they keep going after the cap */
    if (crossed(before, after, XP_CUE_EVERY_XP)) {
        events |= XP_EVT_CUE;
    }
    if (crossed(before, after, PERSIST_SAVE_EVERY_XP)) {
        events |= XP_EVT_SAVE_DUE;
    }

    uint32_t gained = after - before;
    uint32_t old_xp = state->xp;
    if (gained >= (XP_MAX - old_xp)) {
        state->xp = XP_MAX;
        events |= XP_EVT_CAPPED;
    } else {
        state->xp = old_xp + gained;
    }
    if (state->xp != old_xp) {
        events |= XP_EVT_GAINED;
        if (xp_level(state->xp) > xp_level(old_xp)) {
            events |= XP_EVT_LEVEL_UP;
        }
    }
    return events;
}

void xp_session_end(xp_state_t *state)
{
    state->in_session = false;
    state->session_us = 0U;
    state->session_xp = 0U;
    state->counted_s = 0U;
}
