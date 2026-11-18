/* Host tests for the session state machine (components/session). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "session.h"

#define S 1000000ULL
#define MIN (60ULL * S)

static session_cfg_t make_cfg(void)
{
    session_cfg_t cfg;
    cfg.confirm_us = 10ULL * S;
    cfg.away_end_us = 30ULL * MIN;
    cfg.returned_end_us = 5ULL * MIN;
    cfg.suspended_end_us = 30ULL * MIN;
    return cfg;
}

static session_input_t in(bool radar, bool camera)
{
    session_input_t input;
    memset(&input, 0, sizeof(input));
    input.source[SESSION_SRC_RADAR].healthy = true;
    input.source[SESSION_SRC_RADAR].present = radar;
    input.source[SESSION_SRC_CAMERA].healthy = true;
    input.source[SESSION_SRC_CAMERA].present = camera;
    return input;
}

/* Steps once a second for `seconds`; returns every action seen and adds
 * the confirmed time to *total.
 */
static uint32_t run(session_t *s, session_input_t input, uint64_t *now,
                    unsigned int seconds, uint64_t *total)
{
    uint32_t actions = 0U;
    for (unsigned int i = 0U; i < seconds; ++i) {
        uint64_t confirmed = 0U;
        *now += S;
        actions |= session_step(s, &input, *now, &confirmed);
        *total += confirmed;
        input.touch = false;
        input.end_hold = false;
    }
    return actions;
}

static session_input_t touch(session_input_t input)
{
    input.touch = true;
    return input;
}

static void test_start_and_count(void)
{
    session_cfg_t cfg = make_cfg();
    session_t s;
    uint64_t now = 5ULL * S;
    uint64_t total = 0U;

    session_init(&s, &cfg, now);
    assert(s.state == SESSION_WAITING);
    /* Nothing counts and nothing happens before the first touch. */
    assert(run(&s, in(true, true), &now, 30U, &total) == SESSION_ACT_NONE);
    assert(total == 0U);
    uint32_t a = run(&s, touch(in(true, true)), &now, 1U, &total);
    assert(a == (SESSION_ACT_CHANGED | SESSION_ACT_START));
    assert(s.state == SESSION_STUDYING && session_motion_allowed(&s));
    (void)run(&s, in(true, true), &now, 600U, &total);
    assert(total == 600ULL * S);
    /* One source is enough (the camera often misses a seated person). */
    (void)run(&s, in(true, false), &now, 60U, &total);
    (void)run(&s, in(false, true), &now, 60U, &total);
    assert(s.state == SESSION_STUDYING && total == 720ULL * S);
    puts("session start and count ok");
}

static void test_absence(void)
{
    session_cfg_t cfg = make_cfg();
    session_t s;
    uint64_t now = 0U;
    uint64_t total = 0U;

    session_init(&s, &cfg, now);
    (void)run(&s, touch(in(true, true)), &now, 1U, &total);
    (void)run(&s, in(true, true), &now, 100U, &total);
    assert(total == 100ULL * S);

    /* A short gap (under 10 s) is provisional and then counted. */
    uint32_t a = run(&s, in(false, false), &now, 6U, &total);
    assert((a & SESSION_ACT_AWAY) == 0U);
    assert(s.state == SESSION_ABSENCE_PENDING && !session_motion_allowed(&s));
    assert(total == 101ULL * S);  /* the step that noticed still counted */
    (void)run(&s, in(true, false), &now, 1U, &total);
    assert(s.state == SESSION_STUDYING && s.false_pending == 1U);
    assert(total == 107ULL * S);  /* nothing lost */

    /* A real absence: AWAY after 10 s, one alert, pending time dropped. */
    uint64_t before = total;
    a = run(&s, in(false, false), &now, 20U, &total);
    assert(s.state == SESSION_AWAY && s.episode == 1U);
    assert((a & SESSION_ACT_AWAY) != 0U && (a & SESSION_ACT_NOTIFY) != 0U);
    assert(total == before + S);
    a = run(&s, in(false, false), &now, 300U, &total);
    assert((a & SESSION_ACT_NOTIFY) == 0U && total == before + S);

    /* Back, but no touch yet: prompt once, still not counting. */
    a = run(&s, in(true, true), &now, 5U, &total);
    assert(s.state == SESSION_RETURNED);
    assert((a & SESSION_ACT_RETURN_PROMPT) != 0U);
    assert(!session_motion_allowed(&s) && total == before + S);
    /* Leaves again before touching: same episode, no second alert. */
    a = run(&s, in(false, false), &now, 5U, &total);
    assert(s.state == SESSION_AWAY && s.episode == 1U);
    assert((a & SESSION_ACT_NOTIFY) == 0U);
    (void)run(&s, in(true, true), &now, 2U, &total);
    /* Touch resumes; counting restarts from the touch. */
    a = run(&s, touch(in(true, true)), &now, 1U, &total);
    assert(s.state == SESSION_STUDYING && (a & SESSION_ACT_RESUME) != 0U);
    (void)run(&s, in(true, true), &now, 10U, &total);
    assert(total == before + S + (10ULL * S));
    puts("session absence ok");
}

static void test_timeouts_and_end(void)
{
    session_cfg_t cfg = make_cfg();
    session_t s;
    uint64_t now = 0U;
    uint64_t total = 0U;

    /* FR22: 30 min away ends the session. */
    session_init(&s, &cfg, now);
    (void)run(&s, touch(in(true, true)), &now, 1U, &total);
    (void)run(&s, in(false, false), &now, 29U * 60U, &total);
    assert(s.state == SESSION_AWAY);
    uint32_t a = run(&s, in(false, false), &now, 120U, &total);
    assert(s.state == SESSION_ENDED && (a & SESSION_ACT_END) != 0U);
    assert(session_motion_allowed(&s));

    /* FR16: 5 min in RETURNED without a touch ends it. */
    a = run(&s, touch(in(true, true)), &now, 1U, &total);
    assert((a & SESSION_ACT_START) != 0U && s.sessions_started == 2U);
    (void)run(&s, in(false, false), &now, 15U, &total);
    (void)run(&s, in(true, true), &now, 4U * 60U, &total);
    assert(s.state == SESSION_RETURNED);
    (void)run(&s, in(true, true), &now, 90U, &total);
    assert(s.state == SESSION_ENDED);

    /* A touch in RETURNED with nobody seen is refused (FR17). The
     * radar is down here, so the missing camera reading means absent
     * only after it was present: use an unhealthy-radar, absent-camera
     * input after the return.
     */
    (void)run(&s, touch(in(true, true)), &now, 1U, &total);
    (void)run(&s, in(false, false), &now, 15U, &total);
    (void)run(&s, in(true, true), &now, 1U, &total);
    assert(s.state == SESSION_RETURNED);
    session_input_t none = in(false, false);
    none.source[SESSION_SRC_RADAR].healthy = false;
    none.source[SESSION_SRC_CAMERA].healthy = false;
    a = run(&s, touch(none), &now, 1U, &total);
    assert(s.state == SESSION_RETURNED && (a & SESSION_ACT_DENIED) != 0U);

    /* Button A held 3 s ends an active session from any state. */
    session_input_t hold = in(true, true);
    hold.end_hold = true;
    a = run(&s, hold, &now, 1U, &total);
    assert(s.state == SESSION_ENDED && (a & SESSION_ACT_END) != 0U);
    /* ...and does nothing when no session is running. */
    a = run(&s, hold, &now, 1U, &total);
    assert(a == SESSION_ACT_NONE);
    puts("session timeouts and end ok");
}

static void test_faults(void)
{
    session_cfg_t cfg = make_cfg();
    session_t s;
    uint64_t now = 0U;
    uint64_t total = 0U;
    session_input_t radar_only = in(true, false);
    session_input_t dead = in(false, false);

    radar_only.source[SESSION_SRC_CAMERA].healthy = false;
    dead.source[SESSION_SRC_RADAR].healthy = false;
    dead.source[SESSION_SRC_CAMERA].healthy = false;

    session_init(&s, &cfg, now);
    (void)run(&s, touch(in(true, true)), &now, 1U, &total);
    /* FR23 / NFR5: XIAO gone, the radar alone carries on. */
    (void)run(&s, radar_only, &now, 120U, &total);
    assert(s.state == SESSION_STUDYING && total == 120ULL * S);
    /* An unhealthy camera never causes an absence by itself. */
    radar_only.source[SESSION_SRC_CAMERA].present = false;
    (void)run(&s, radar_only, &now, 60U, &total);
    assert(s.state == SESSION_STUDYING);

    /* Both down: SUSPENDED, time stops. */
    uint64_t before = total;
    uint32_t a = run(&s, dead, &now, 30U, &total);
    assert(s.state == SESSION_SUSPENDED && (a & SESSION_ACT_SUSPEND) != 0U);
    assert(total == before + S && !session_motion_allowed(&s));
    /* A sensor coming back is not enough: presence and a touch. */
    (void)run(&s, in(true, true), &now, 30U, &total);
    assert(s.state == SESSION_SUSPENDED && total == before + S);
    a = run(&s, touch(dead), &now, 1U, &total);
    assert(s.state == SESSION_SUSPENDED && (a & SESSION_ACT_DENIED) != 0U);
    a = run(&s, touch(in(true, false)), &now, 1U, &total);
    assert(s.state == SESSION_STUDYING && (a & SESSION_ACT_RESUME) != 0U);
    /* 30 min suspended ends the session. */
    (void)run(&s, dead, &now, 31U * 60U, &total);
    assert(s.state == SESSION_ENDED);
    puts("session faults ok");
}

int main(void)
{
    test_start_and_count();
    test_absence();
    test_timeouts_and_end();
    test_faults();
    puts("Session tests passed.");
    return 0;
}
