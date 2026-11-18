#ifndef SESSION_H
#define SESSION_H

/* Study-session state machine (control_task in Week 6 Sections 3 and 5).
 *
 * Pure integer logic with no hardware calls, so it is host-tested
 * (pico/tests/test_session.c). The app feeds it presence evidence and
 * input events and carries out the actions it returns.
 *
 *   WAITING ---touch---> STUDYING <--presence back-- ABSENCE_PENDING
 *                           |  all healthy sources absent  ^
 *                           +------------------------------+
 *   ABSENCE_PENDING --absent for confirm_us (NFR3)--> AWAY
 *   AWAY --presence--> RETURNED --touch while present (FR17)--> STUDYING
 *   AWAY 30 min (FR22), RETURNED 5 min (FR16), A held 3 s --> ENDED
 *   no healthy presence source (FR23) --> SUSPENDED --touch while a
 *       healthy source sees someone--> STUDYING; 30 min --> ENDED
 *   ENDED --touch--> STUDYING (new session)
 *
 * Eligible time (FR14): counted in STUDYING. Time in ABSENCE_PENDING is
 * provisional: added if the person turns out to be there, dropped if the
 * absence is confirmed.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SESSION_WAITING = 0,      /* boot: waiting for the first touch */
    SESSION_STUDYING,
    SESSION_ABSENCE_PENDING,
    SESSION_AWAY,
    SESSION_RETURNED,
    SESSION_SUSPENDED,
    SESSION_ENDED,
    SESSION_STATE_COUNT
} session_state_t;

/* One presence source (radar, camera). */
typedef struct {
    bool healthy;   /* working and its reading is fresh */
    bool present;   /* it sees someone (only read when healthy) */
} session_source_t;

#define SESSION_SOURCES 2U
#define SESSION_SRC_RADAR  0U
#define SESSION_SRC_CAMERA 1U

typedef struct {
    session_source_t source[SESSION_SOURCES];
    bool touch;      /* a touch press since the last step */
    bool end_hold;   /* Button A held 3 s since the last step */
} session_input_t;

/* Bits returned by session_step: what the app must do now. */
typedef enum {
    SESSION_ACT_NONE          = 0x000U,
    SESSION_ACT_CHANGED       = 0x001U, /* state changed: redraw, LEDs */
    SESSION_ACT_START         = 0x002U, /* new session: greet */
    SESSION_ACT_AWAY          = 0x004U, /* absence confirmed: react, save */
    SESSION_ACT_NOTIFY        = 0x008U, /* send the absence alert (FR5) */
    SESSION_ACT_RETURN_PROMPT = 0x010U, /* person is back: ask for a touch */
    SESSION_ACT_RESUME        = 0x020U, /* resumed by touch */
    SESSION_ACT_END           = 0x040U, /* session over: save, maintain */
    SESSION_ACT_SUSPEND       = 0x080U, /* no healthy sensor: error cue */
    SESSION_ACT_DENIED        = 0x100U  /* touch ignored: nobody is seen */
} session_action_t;

typedef struct {
    uint64_t confirm_us;        /* NFR3 absence window */
    uint64_t away_end_us;       /* FR22: end after this long away */
    uint64_t returned_end_us;   /* FR16: end after this long un-resumed */
    uint64_t suspended_end_us;  /* FR23 */
} session_cfg_t;

typedef struct {
    session_cfg_t cfg;
    session_state_t state;
    uint64_t last_us;           /* time of the previous step */
    uint64_t state_since_us;
    uint64_t absent_since_us;   /* start of the current absence */
    uint64_t provisional_us;    /* time in ABSENCE_PENDING, not yet counted */
    uint64_t eligible_us;       /* confirmed time, this session */
    uint32_t episode;           /* absence episodes since boot (alert id) */
    uint32_t sessions_started;
    uint32_t false_pending;     /* pending windows that ended with presence */
} session_t;

void session_init(session_t *session, const session_cfg_t *cfg,
                  uint64_t now_us);

/* Advances the state machine. *confirmed_us receives the eligible time to
 * add to XP for this step (0 in most states). Returns session_action_t
 * bits. Call every loop; never blocks.
 */
uint32_t session_step(session_t *session, const session_input_t *input,
                      uint64_t now_us, uint64_t *confirmed_us);

/* NFR16: servo moves are allowed only in WAITING, STUDYING and ENDED. */
bool session_motion_allowed(const session_t *session);
/* True in the states that belong to a running session. */
bool session_active(const session_t *session);
const char *session_state_name(session_state_t state);

#endif /* SESSION_H */
