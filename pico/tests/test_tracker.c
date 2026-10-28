/* Host tests for the base demo tracker. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tracker.h"

#define MS 1000ULL

static tracker_cfg_t make_cfg(void)
{
    tracker_cfg_t cfg;
    cfg.min_range_mm = 300;
    cfg.max_range_mm = 2500;
    cfg.speed_min_cm_s = 5;
    cfg.radar_sign = 1;
    cfg.radar_offset_ddeg = 0;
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

int main(void)
{
    test_bearing();
    test_pick();
    test_smoothing_and_deadband();
    test_blanking_and_return();
    test_median_and_confirm();
    puts("Tracker tests passed.");
    return 0;
}
