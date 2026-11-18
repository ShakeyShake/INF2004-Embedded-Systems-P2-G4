/* Host tests for the base demo tracker. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tracker.h"

#define MS 1000ULL

static tracker_cfg_t make_cfg(void)
{
    tracker_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));   /* new tuning fields off = original behaviour */
    cfg.min_range_mm = 300;
    cfg.max_range_mm = 2500;
    cfg.speed_min_cm_s = 5;
    cfg.radar_sign = 1;
    cfg.radar_offset_ddeg = 0;
    cfg.radar_on_head = false;
    cfg.limit_ddeg = 450;
    cfg.deadband_ddeg = 80;
    cfg.min_samples = 3U;
    cfg.confirm_windows = 1U;  /* tests below set 2 where it matters */
    cfg.period_us = 2000U * 1000U;
    cfg.settle_us = 600U * 1000U;
    cfg.return_us = 10000U * 1000U;
    cfg.return_enabled = true;
    return cfg;
}

static ld2450_report_t one_target(int16_t x, int16_t y, int16_t speed)
{
    ld2450_report_t report;
    memset(&report, 0, sizeof(report));
    report.targets[0].present = true;
    report.targets[0].x_mm = x;
    report.targets[0].y_mm = y;
    report.targets[0].speed_cm_s = speed;
    return report;
}

static void test_bearing(void)
{
    assert(tracker_bearing_ddeg(0, 1000) == 0);
    assert(tracker_bearing_ddeg(1000, 1000) == 450);
    assert(tracker_bearing_ddeg(-1000, 1000) == -450);
    assert(tracker_bearing_ddeg(5000, 1000) == 450);  /* saturates */
    /* atan(0.5) = 26.57 deg; atan(0.1) = 5.71 deg; atan(0.75) = 36.87 */
    assert(tracker_bearing_ddeg(500, 1000) == 266);
    assert(tracker_bearing_ddeg(-500, 1000) == -266);
    int32_t b = tracker_bearing_ddeg(100, 1000);
    assert((b >= 56) && (b <= 58));
    b = tracker_bearing_ddeg(750, 1000);
    assert((b >= 368) && (b <= 370));
    /* Monotonic over the whole range. */
    int32_t last = -1;
    for (int32_t x = 0; x < 2000; x += 7) {
        b = tracker_bearing_ddeg(x, 2000);
        assert(b >= last);
        last = b;
    }
}

static void test_pick(void)
{
    tracker_cfg_t cfg = make_cfg();
    ld2450_report_t report;
    ld2450_target_t t;

    memset(&report, 0, sizeof(report));
    assert(!tracker_pick(&cfg, &report, &t));
    /* Too close (the gimbal head), too far, and too wide are ignored. */
    report = one_target(0, 250, 0);
    assert(!tracker_pick(&cfg, &report, &t));
    report = one_target(0, 3000, 0);
    assert(!tracker_pick(&cfg, &report, &t));
    report = one_target(900, 800, 0);
    assert(!tracker_pick(&cfg, &report, &t));
    /* Nearest wins among still targets; a moving one beats both. */
    report = one_target(100, 1500, 0);
    report.targets[1].present = true;
    report.targets[1].x_mm = -200;
    report.targets[1].y_mm = 700;
    assert(tracker_pick(&cfg, &report, &t) && (t.y_mm == 700));
    report.targets[2].present = true;
    report.targets[2].x_mm = 300;
    report.targets[2].y_mm = 2000;
    report.targets[2].speed_cm_s = -30;
    assert(tracker_pick(&cfg, &report, &t) && (t.y_mm == 2000));
}

static void test_smoothing_and_deadband(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 999;
    uint64_t now = 1000000U;

    tracker_init(&tr, &cfg, now);
    /* Only 2 samples in the window: no decision. */
    ld2450_report_t r = one_target(500, 1000, 0);   /* 26.6 deg */
    tracker_feed(&tr, &r, false, now += 100 * MS);
    tracker_feed(&tr, &r, false, now += 100 * MS);
    assert(tracker_decide(&tr, 0, &target, now += 1900 * MS) == TRACK_HOLD);
    assert(target == 999);
    /* Enough samples: rounded average, outside the deadband: move. */
    for (int i = 0; i < 5; ++i) {
        tracker_feed(&tr, &r, false, now += 100 * MS);
    }
    assert(tracker_decide(&tr, 0, &target, now += 100 * MS) == TRACK_HOLD);
    assert(tracker_decide(&tr, 0, &target, now += 2000 * MS) == TRACK_MOVE);
    assert(target == 266);
    /* Jitter inside the 8 deg deadband does not move the servo. */
    ld2450_report_t a = one_target(520, 1000, 0);
    ld2450_report_t b = one_target(450, 1000, 0);
    for (int i = 0; i < 6; ++i) {
        tracker_feed(&tr, (i % 2) ? &a : &b, false, now += 300 * MS);
    }
    assert(tracker_decide(&tr, 266, &target, now += 300 * MS) == TRACK_HOLD);
    /* Negative bearings round away from zero symmetrically. */
    ld2450_report_t left = one_target(-500, 1000, 0);
    for (int i = 0; i < 4; ++i) {
        tracker_feed(&tr, &left, false, now += 300 * MS);
    }
    assert(tracker_decide(&tr, 266, &target, now += 2000 * MS) == TRACK_MOVE);
    assert(target == -266);
}

static void test_blanking_and_return(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 0;
    uint64_t now = 5000000U;
    ld2450_report_t r = one_target(500, 1000, 0);

    tracker_init(&tr, &cfg, now);
    /* While moving, and for 600 ms after, samples are blanked. */
    tracker_note_motion(&tr, now);
    tracker_feed(&tr, &r, true, now += 100 * MS);
    tracker_feed(&tr, &r, false, now += 300 * MS);
    tracker_feed(&tr, &r, false, now += 300 * MS);  /* 600 ms after: ok */
    tracker_feed(&tr, &r, false, now += 100 * MS);
    uint64_t last_seen = now;  /* last report with a target */
    assert(tr.blanked == 2U && tr.samples == 2U);
    /* Blanked samples do not count toward a decision. */
    assert(tracker_decide(&tr, 0, &target, now += 2000 * MS) == TRACK_HOLD);

    /* No target for 10 s: one return to centre, then hold. */
    ld2450_report_t empty;
    memset(&empty, 0, sizeof(empty));
    tracker_action_t action = TRACK_HOLD;
    while (now < last_seen + 12000 * MS) {
        tracker_feed(&tr, &empty, false, now += 100 * MS);
        tracker_action_t a = tracker_decide(&tr, 200, &target, now);
        if (a != TRACK_HOLD) {
            assert(action == TRACK_HOLD);  /* only once */
            action = a;
            assert(now >= last_seen + 10000 * MS);
        }
    }
    assert(action == TRACK_RETURN && target == 0 && tr.returns == 1U);
    /* Disabled return: never moves. */
    cfg.return_enabled = false;
    tracker_init(&tr, &cfg, now);
    for (int i = 0; i < 200; ++i) {
        assert(tracker_decide(&tr, 200, &target, now += 100 * MS)
               == TRACK_HOLD);
    }
    /* Sign and offset map the radar to pan, and the clamp holds. */
    cfg = make_cfg();
    cfg.radar_sign = -1;
    cfg.radar_offset_ddeg = 50;
    cfg.limit_ddeg = 300;
    tracker_init(&tr, &cfg, now);
    ld2450_report_t wide = one_target(900, 1000, 0);  /* 42 deg */
    for (int i = 0; i < 3; ++i) {
        tracker_feed(&tr, &wide, false, now += 300 * MS);
    }
    assert(tracker_decide(&tr, 0, &target, now += 2000 * MS) == TRACK_MOVE);
    assert(target == -300);
}

/* Feeds n reports of one target, 100 ms apart. */
static void feed_n(tracker_t *tr, int16_t x, int16_t y, int n, uint64_t *now)
{
    ld2450_report_t r = one_target(x, y, 0);
    for (int i = 0; i < n; ++i) {
        tracker_feed(tr, &r, false, *now += 100 * MS);
    }
}

static void test_median_and_confirm(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 999;
    uint64_t now = 1000000U;

    cfg.confirm_windows = 2U;
    cfg.period_us = 500U * 1000U;

    /* Median: 4 readings at 0 deg and 3 wild ones at 40 deg -> 0. */
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 0, 1000, 4, &now);
    feed_n(&tr, 840, 1000, 3, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);

    /* A brief lean: one window out at +26.6 deg, then back. No move. */
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 500, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    feed_n(&tr, 0, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    feed_n(&tr, 500, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);

    /* Opposite sides in consecutive windows never confirm. */
    feed_n(&tr, -500, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    feed_n(&tr, 500, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);

    /* A real move: two windows in a row on the same side -> move. */
    feed_n(&tr, 520, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE);
    assert((target >= 266) && (target <= 280));

    /* Too few readings in between resets the confirmation. */
    feed_n(&tr, -500, 1000, 5, &now);
    assert(tracker_decide(&tr, 270, &target, now) == TRACK_HOLD);
    feed_n(&tr, -500, 1000, 1, &now);
    now += 400 * MS;
    assert(tracker_decide(&tr, 270, &target, now) == TRACK_HOLD);
    feed_n(&tr, -500, 1000, 5, &now);
    assert(tracker_decide(&tr, 270, &target, now) == TRACK_HOLD);
    feed_n(&tr, -500, 1000, 5, &now);
    assert(tracker_decide(&tr, 270, &target, now) == TRACK_MOVE);
    assert(target == -266);
}

/* sensitivity tuning: fast confirm, spread gate, target gate */
static void test_tuning(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 999;
    uint64_t now = 0U;

    cfg.confirm_windows = 2U;
    cfg.period_us = 500U * 1000U;
    cfg.fast_offset_ddeg = 250;

    /* small shift (x=300 @ 1 m ~ 16.7 deg) still needs 2 windows */
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 300, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    feed_n(&tr, 300, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE);

    /* big shift (x=600 @ 1 m ~ 31 deg) moves after 1 window */
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 600, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE && target > 250);

    /* fidgeting: bearings all over the place -> no move, counted */
    cfg.fast_offset_ddeg = 0;
    cfg.confirm_windows = 1U;
    cfg.max_spread_ddeg = 120;
    tracker_init(&tr, &cfg, now);
    {
        static const int16_t xs[] = {0, 400, -300, 500, -100};
        for (unsigned int i = 0U; i < 5U; ++i) {
            ld2450_report_t r = one_target(xs[i], 1000, 0);
            tracker_feed(&tr, &r, false, now += 100 * MS);
        }
    }
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    assert(tr.spread_skips == 1U);

    /* gate: locked on the user at centre, a second person at +30 deg is ignored */
    cfg.max_spread_ddeg = 0;
    cfg.gate_ddeg = 150;
    cfg.lock_us = 1000U * 1000U;
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 0, 800, 3, &now);
    {
        ld2450_report_t r = one_target(0, 800, 0);
        r.targets[1].present = true;
        r.targets[1].x_mm = 600;
        r.targets[1].y_mm = 1000;
        r.targets[1].speed_cm_s = 40;   /* moving - the old picker would grab this one */
        for (int i = 0; i < 5; ++i) {
            tracker_feed(&tr, &r, false, now += 100 * MS);
        }
    }
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    assert(tr.last_bearing_ddeg == 0);

    /* user gone longer than lock_us -> gate drops, re-acquires whoever is there */
    {
        ld2450_report_t r = one_target(600, 1000, 0);
        tracker_feed(&tr, &r, false, now += 200 * MS);
        assert(tr.gated_out == 1U);
        now += 1100 * MS;
        for (int i = 0; i < 5; ++i) {
            tracker_feed(&tr, &r, false, now += 100 * MS);
        }
    }
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE && target > 250);

    /* follow-up: first move lands short, the 6 deg leftover is under the deadband
     * but inside the follow-up window it still gets corrected - and not after it
     */
    cfg = make_cfg();
    cfg.confirm_windows = 1U;
    cfg.period_us = 500U * 1000U;
    cfg.deadband_ddeg = 100;
    cfg.follow_up_ddeg = 40;
    cfg.follow_up_us = 3000U * 1000U;
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 230, 1000, 5, &now);                 /* ~13 deg */
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE);
    int32_t landed = target;
    feed_n(&tr, 340, 1000, 5, &now);                 /* person kept going to ~19 deg */
    assert(tracker_decide(&tr, landed, &target, now) == TRACK_MOVE && target > 180);
    landed = target;
    now += 4000U * MS;
    feed_n(&tr, 250, 1000, 5, &now);                 /* 5 deg back, window expired */
    assert(tracker_decide(&tr, landed, &target, now) == TRACK_HOLD);

    /* distance deadband: close up a 10 cm lean (11 deg) is ignored, far away
     * a 16 cm shift (only 7.6 deg) still moves the head
     */
    cfg = make_cfg();
    cfg.confirm_windows = 1U;
    cfg.period_us = 500U * 1000U;
    cfg.deadband_ddeg = 150;
    cfg.deadband_mm = 130;
    cfg.deadband_min_ddeg = 50;
    tracker_init(&tr, &cfg, now);
    feed_n(&tr, 100, 500, 5, &now);                  /* 11.3 deg at 50 cm */
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    assert(tr.last_deadband_ddeg > 140 && tr.last_deadband_ddeg < 150);
    feed_n(&tr, 160, 1200, 5, &now);                 /* 7.6 deg at 1.2 m */
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE);
    assert(tr.last_deadband_ddeg >= 50 && tr.last_deadband_ddeg < 70);
    puts("tracker tuning ok");
}

/* Radar on the pan head: it measures from where the head points. A
 * person 20 deg to one side must bring the head to 20 deg and keep it
 * there, not halfway and not back to centre.
 */
static void test_radar_on_head(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 999;
    int32_t head = 0;
    uint64_t now = 1000000U;

    cfg.radar_on_head = true;
    cfg.period_us = 400U * 1000U;
    cfg.confirm_windows = 1U;
    cfg.limit_ddeg = 300;
    tracker_init(&tr, &cfg, now);
    /* Person 20 deg to the side of the base; head at 0 sees them at 20. */
    tracker_set_head(&tr, head);
    feed_n(&tr, 364, 1000, 5, &now);
    assert(tracker_decide(&tr, head, &target, now) == TRACK_MOVE);
    assert(target > 190 && target < 210);
    head = target;
    /* The head now faces them, so the radar sees them straight ahead. */
    tracker_set_head(&tr, head);
    feed_n(&tr, 0, 1000, 5, &now);
    assert(tracker_decide(&tr, head, &target, now) == TRACK_HOLD);
    /* They move back in front of the base: 20 deg the other way. */
    feed_n(&tr, -364, 1000, 5, &now);
    assert(tracker_decide(&tr, head, &target, now) == TRACK_MOVE);
    assert(target > -10 && target < 10);
    /* With the head at the limit, a target further out stays clamped. */
    head = 300;
    tracker_set_head(&tr, head);
    feed_n(&tr, 364, 1000, 5, &now);
    assert(tracker_decide(&tr, head, &target, now) == TRACK_HOLD);
    puts("tracker radar-on-head ok");
}

/* Motion arming: a still target is ignored until something moves; the
 * mover is followed after it stops; a head move forgets it again.
 */
static void test_motion_arming(void)
{
    tracker_cfg_t cfg = make_cfg();
    tracker_t tr;
    int32_t target = 999;
    uint64_t now = 1000000U;
    ld2450_report_t r;

    cfg.motion_arm_us = 3000U * 1000U;
    cfg.motion_min_reports = 2U;
    cfg.gate_ddeg = 100;
    cfg.period_us = 400U * 1000U;
    cfg.settle_us = 500U * 1000U;
    tracker_init(&tr, &cfg, now);
    /* A still target 20 deg off, however long, moves nothing. */
    feed_n(&tr, 364, 1000, 20, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    assert(tr.ignored_still == 20U && tr.samples == 0U);
    /* One moving report alone is not enough. */
    r = one_target(364, 1000, 30);
    tracker_feed(&tr, &r, false, now += 100 * MS);
    feed_n(&tr, 364, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    /* It moves in three reports, then sits still: now it is followed. */
    for (int i = 0; i < 3; ++i) {
        tracker_feed(&tr, &r, false, now += 100 * MS);
    }
    feed_n(&tr, 364, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_MOVE);
    assert(target > 190 && target < 210);
    /* The head turns: whatever shows up afterwards is ignored again. */
    tracker_feed(&tr, &r, true, now += 100 * MS);
    now += 600 * MS;
    feed_n(&tr, -364, 1000, 10, &now);
    assert(tracker_decide(&tr, 200, &target, now) == TRACK_HOLD);
    /* Following stops motion_arm_us after the last movement. */
    for (int i = 0; i < 3; ++i) {
        tracker_feed(&tr, &r, false, now += 100 * MS);
    }
    now += 3100 * MS;
    (void)tracker_decide(&tr, 200, &target, now);
    feed_n(&tr, 364, 1000, 5, &now);
    assert(tracker_decide(&tr, 0, &target, now) == TRACK_HOLD);
    puts("tracker motion arming ok");
}

int main(void)
{
    test_motion_arming();
    test_radar_on_head();
    test_bearing();
    test_pick();
    test_smoothing_and_deadband();
    test_blanking_and_return();
    test_median_and_confirm();
    test_tuning();
    puts("Tracker tests passed.");
    return 0;
}
