#include <string.h>
#include "session.h"

typedef enum {
    FUSED_PRESENT = 0,
    FUSED_ABSENT,
    FUSED_UNKNOWN   /* no healthy source */
} fused_t;

/* NFR3: present if any healthy source sees someone; absent only when
 * every healthy source agrees; unknown with no healthy source.
 */
static fused_t fuse(const session_input_t *input)
{
    bool any_healthy = false;

    for (unsigned int i = 0U; i < SESSION_SOURCES; ++i) {
        if (input->source[i].healthy) {
            any_healthy = true;
            if (input->source[i].present) {
                return FUSED_PRESENT;
            }
        }
    }
    return any_healthy ? FUSED_ABSENT : FUSED_UNKNOWN;
}

static uint32_t enter(session_t *session, session_state_t state,
                      uint64_t now_us)
{
    session->state = state;
    session->state_since_us = now_us;
    return SESSION_ACT_CHANGED;
}

static uint32_t start_session(session_t *session, uint64_t now_us)
{
    session->eligible_us = 0U;
    session->provisional_us = 0U;
    ++session->sessions_started;
    return enter(session, SESSION_STUDYING, now_us) | SESSION_ACT_START;
}

static uint32_t end_session(session_t *session, uint64_t now_us)
{
    session->provisional_us = 0U;
    return enter(session, SESSION_ENDED, now_us) | SESSION_ACT_END;
}

void session_init(session_t *session, const session_cfg_t *cfg,
                  uint64_t now_us)
{
    memset(session, 0, sizeof(*session));
    session->cfg = *cfg;
    session->state = SESSION_WAITING;
    session->last_us = now_us;
    session->state_since_us = now_us;
}

uint32_t session_step(session_t *session, const session_input_t *input,
                      uint64_t now_us, uint64_t *confirmed_us)
{
    uint64_t delta = now_us - session->last_us;
    uint64_t in_state = now_us - session->state_since_us;
    fused_t fused = fuse(input);
    uint32_t actions = SESSION_ACT_NONE;
    uint64_t confirmed = 0U;

    session->last_us = now_us;

    if (input->end_hold && session_active(session)) {
        /* Time already confirmed stays; provisional time is dropped. */
        actions = end_session(session, now_us);
    } else {
        switch (session->state) {
        case SESSION_WAITING:
        case SESSION_ENDED:
            if (input->touch) {
                actions = start_session(session, now_us);
            }
            break;

        case SESSION_STUDYING:
            confirmed = delta;
            if (fused == FUSED_UNKNOWN) {
                actions = enter(session, SESSION_SUSPENDED, now_us)
                    | SESSION_ACT_SUSPEND;
            } else if (fused == FUSED_ABSENT) {
                session->absent_since_us = now_us;
                session->provisional_us = 0U;
                actions = enter(session, SESSION_ABSENCE_PENDING, now_us);
            } else {
                /* present: keep counting */
            }
            break;

        case SESSION_ABSENCE_PENDING:
            session->provisional_us += delta;
            if (fused == FUSED_PRESENT) {
                /* They were there all along: the time counts. */
                confirmed = session->provisional_us;
                session->provisional_us = 0U;
                ++session->false_pending;
                actions = enter(session, SESSION_STUDYING, now_us);
            } else if (fused == FUSED_UNKNOWN) {
                session->provisional_us = 0U;
                actions = enter(session, SESSION_SUSPENDED, now_us)
                    | SESSION_ACT_SUSPEND;
            } else if ((now_us - session->absent_since_us)
                       >= session->cfg.confirm_us) {
                session->provisional_us = 0U;
                ++session->episode;
                actions = enter(session, SESSION_AWAY, now_us)
                    | SESSION_ACT_AWAY | SESSION_ACT_NOTIFY;
            } else {
                /* still inside the absence window */
            }
            break;

        case SESSION_AWAY:
            if ((now_us - session->absent_since_us)
                >= session->cfg.away_end_us) {
                actions = end_session(session, now_us);
            } else if (fused == FUSED_PRESENT) {
                actions = enter(session, SESSION_RETURNED, now_us)
                    | SESSION_ACT_RETURN_PROMPT;
            } else {
                /* still away (or sensors down: stay away) */
            }
            break;

        case SESSION_RETURNED:
            if (input->touch && (fused == FUSED_PRESENT)) {
                actions = enter(session, SESSION_STUDYING, now_us)
                    | SESSION_ACT_RESUME;
            } else if (in_state >= session->cfg.returned_end_us) {
                actions = end_session(session, now_us);
            } else if (fused == FUSED_ABSENT) {
                /* Left again before resuming: same episode, no new alert. */
                actions = enter(session, SESSION_AWAY, now_us);
            } else if (input->touch) {
                actions = SESSION_ACT_DENIED;
            } else {
                /* waiting for the touch */
            }
            break;

        case SESSION_SUSPENDED:
            if (input->touch && (fused == FUSED_PRESENT)) {
                actions = enter(session, SESSION_STUDYING, now_us)
                    | SESSION_ACT_RESUME;
            } else if (in_state >= session->cfg.suspended_end_us) {
                actions = end_session(session, now_us);
            } else if (input->touch) {
                actions = SESSION_ACT_DENIED;
            } else {
                /* waiting for a sensor and a touch */
            }
            break;

        default:
            break;
        }
    }
    session->eligible_us += confirmed;
    if (confirmed_us != NULL) {
        *confirmed_us = confirmed;
    }
    return actions;
}

bool session_motion_allowed(const session_t *session)
{
    return (session->state == SESSION_WAITING)
        || (session->state == SESSION_STUDYING)
        || (session->state == SESSION_ENDED);
}

bool session_active(const session_t *session)
{
    return (session->state != SESSION_WAITING)
        && (session->state != SESSION_ENDED);
}

const char *session_state_name(session_state_t state)
{
    static const char *const names[SESSION_STATE_COUNT] = {
        "waiting", "studying", "absence_pending", "away", "returned",
        "suspended", "ended"
    };
    return ((unsigned int)state < (unsigned int)SESSION_STATE_COUNT)
        ? names[state] : "?";
}
