/* Host tests for the radar presence rule (components/mmwave). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "radar_presence.h"

#define MS 1000ULL
#define S  1000000ULL
#define FRAME_US (90ULL * MS)

static radar_presence_cfg_t make_cfg(void)
{
    radar_presence_cfg_t cfg;
    cfg.min_range_mm = 150;
    cfg.max_range_mm = 1500;
    cfg.side_margin_mm = 200;
    cfg.speed_min_cm_s = 16;
    cfg.still_radius_mm = 300;
    cfg.seen_hold_us = 3ULL * S;
    cfg.still_max_us = 300ULL * S;
    cfg.stale_us = 2500ULL * MS;
    cfg.reacquire_mm = 150;
    cfg.remember_us = 20ULL * S;
    return cfg;
}

static ld2450_report_t one(int16_t x, int16_t y, int16_t speed)
{
    ld2450_report_t r;
    memset(&r, 0, sizeof(r));
    r.targets[0].x_mm = x;
    r.targets[0].y_mm = y;
    r.targets[0].speed_cm_s = speed;
    r.targets[0].present = true;
    return r;
}

static ld2450_report_t none(void)
{
    ld2450_report_t r;
    memset(&r, 0, sizeof(r));
    return r;
}

/* Feeds the report every frame for `seconds`, with the 1 mm frame to
 * frame jitter a real target always has.
 */
static void hold(radar_presence_t *p, ld2450_report_t r, uint64_t *now,
                 uint64_t seconds)
{
    uint64_t end = *now + (seconds * S);
    int16_t x0 = r.targets[0].x_mm;
    unsigned int frame = 0U;
    while (*now < end) {
        *now += FRAME_US;
        r.targets[0].x_mm = (int16_t)(x0 + (int16_t)(frame++ % 2U));
        radar_presence_feed(p, &r, *now);
    }
}

/* Exactly the same report every frame: the LD2450 holding a lost target. */
static void hold_exact(radar_presence_t *p, ld2450_report_t r, uint64_t *now,
                       uint64_t seconds)
{
    uint64_t end = *now + (seconds * S);
    while (*now < end) {
        *now += FRAME_US;
        radar_presence_feed(p, &r, *now);
    }
}

static void test_nothing_until_movement(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    /* a still target alone (the ghost) never counts */
    hold(&p, one(-300, 1000, 0), &now, 60U);
    assert(!radar_presence_present(&p, now));
    hold(&p, one(-300, 400, 24), &now, 1U);
    assert(radar_presence_present(&p, now));
}

/* The step 2 failure: a seated person reading 0 / 8 cm/s for minutes. */
static void test_sitting_still_stays_present(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    for (int i = 0; i < 210; ++i) {   /* 211 s still, with jitter */
        int16_t jx = (int16_t)(-330 + ((i % 5) * 30) - 60);
        int16_t jy = (int16_t)(420 + ((i % 3) * 40) - 40);
        hold(&p, one(jx, jy, (int16_t)((i % 2) * 8)), &now, 1U);
        assert(radar_presence_present(&p, now));
    }
}

/* Step 5: leaving empties the zone; gone 3 s later. */
static void test_leaving(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    hold(&p, one(-330, 420, 0), &now, 20U);
    assert(radar_presence_present(&p, now));
    hold(&p, none(), &now, 2U);
    assert(radar_presence_present(&p, now));
    hold(&p, none(), &now, 2U);
    assert(!radar_presence_present(&p, now));
    /* a still ghost turning up after the spot is forgotten (20 s) does
     * not bring them back
     */
    hold(&p, none(), &now, 20U);
    hold(&p, one(-330, 420, 0), &now, 30U);
    assert(!radar_presence_present(&p, now));
}

/* A still target far from the seat (the head-move ghost) is ignored
 * while the person leaves.
 */
static void test_far_ghost_ignored(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    hold(&p, one(-300, 1000, 0), &now, 4U);
    assert(!radar_presence_present(&p, now));
}

static void test_still_cap(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    hold(&p, one(-330, 420, 0), &now, 298U);
    assert(radar_presence_present(&p, now));
    hold(&p, one(-330, 420, 0), &now, 2U);
    assert(!radar_presence_present(&p, now));
    /* movement re-arms */
    hold(&p, one(-330, 420, 24), &now, 1U);
    assert(radar_presence_present(&p, now));
}

static void test_out_of_zone(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(0, 2000, 48), &now, 2U);       /* too far */
    assert(!radar_presence_present(&p, now));
    hold(&p, one(-1400, 1000, 48), &now, 2U);   /* too far to the side */
    assert(!radar_presence_present(&p, now));
    hold(&p, one(0, 100, 48), &now, 2U);        /* too close */
    assert(!radar_presence_present(&p, now));
}

/* Head moving: the radar is blanked; that time does not count. */
static void test_pause(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    now += 4ULL * S;                 /* 4 s blanked, no feeds */
    radar_presence_pause(&p, 4ULL * S);
    assert(radar_presence_present(&p, now));
    radar_presence_feed(&p, &(ld2450_report_t){0}, now);
    hold(&p, one(-330, 420, 0), &now, 1U);
    assert(radar_presence_present(&p, now));
}

/* Slow drift is followed, a sudden jump is not. */
static void test_drift_and_jump(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    int16_t x = -330;
    for (int i = 0; i < 40; ++i) {     /* 400 mm over 40 s */
        x = (int16_t)(x + 10);
        hold(&p, one(x, 420, 0), &now, 1U);
    }
    assert(radar_presence_present(&p, now));
    hold(&p, one((int16_t)(x + 600), 420, 0), &now, 4U);
    assert(!radar_presence_present(&p, now));
}

/* 2026-11-18 presence_remount5.log: after leaving, the radar repeated
 * -656/749 for 11 s and -975/853 for 17 s; AWAY came 70 s late.
 */
static void test_frozen_reading_drops(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    hold_exact(&p, one(-330, 420, 0), &now, 2U);  /* exact, 2 s: ok */
    assert(radar_presence_present(&p, now));
    hold_exact(&p, one(-330, 420, 0), &now, 4U);  /* frozen 6 s in total */
    assert(!radar_presence_present(&p, now));
    assert(p.frozen > 0U);
}

/* A seated person's readings jitter every frame: never frozen. */
static void test_jitter_is_not_frozen(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-330, 420, 32), &now, 1U);
    for (int i = 0; i < 600; ++i) {           /* 54 s, 1-3 mm jitter */
        now += FRAME_US;
        ld2450_report_t r = one((int16_t)(-330 + (i % 3)),
                                (int16_t)(420 + (i % 2)), 0);
        radar_presence_feed(&p, &r, now);
    }
    assert(radar_presence_present(&p, now));
    assert(p.frozen == 0U);
}

static ld2450_report_t two(int16_t x1, int16_t y1, int16_t v1,
                           int16_t x2, int16_t y2, int16_t v2)
{
    ld2450_report_t r = one(x1, y1, v1);
    r.targets[1].x_mm = x2;
    r.targets[1].y_mm = y2;
    r.targets[1].speed_cm_s = v2;
    r.targets[1].present = true;
    return r;
}

/* 2026-11-18 test3_hour.log: seated at about -100/600, someone moved at
 * 1.3/1.4 m and then an arm at -187/345; the anchor went with them and
 * the seated person (34 cm from it) was dropped: false AWAY.
 */
static void test_mover_elsewhere_keeps_seated_anchor(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-100, 600, 32), &now, 1U);
    hold(&p, one(-100, 600, 0), &now, 30U);
    /* passer-by 2 m away while the person sits still */
    hold(&p, two(-100, 600, 0, 1300, 1400, 48), &now, 2U);
    /* arm moving 30 cm from the body */
    hold(&p, two(-100, 600, 0, -187, 345, 32), &now, 2U);
    hold(&p, one(-120, 660, 0), &now, 20U);
    assert(radar_presence_present(&p, now));
    assert(p.anchor_y_mm > 500);   /* still on the seated person */
}

/* The person gets up and moves away: the anchor goes with the mover. */
static void test_mover_takes_anchor_when_spot_empty(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-100, 600, 32), &now, 1U);
    hold(&p, one(-100, 600, 0), &now, 5U);
    hold(&p, one(500, 700, 40), &now, 1U);   /* only the mover now */
    assert(p.anchor_x_mm >= 500);
    hold(&p, one(500, 700, 0), &now, 5U);
    assert(radar_presence_present(&p, now));
}

/* 2026-11-18 test3_hour2.log: the head turned 41 deg; the seated person
 * at 60 cm moved about 40 cm sideways in the radar's view, outside the
 * anchor, and was dropped.
 */
static void test_reacquire_after_head_turn(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-100, 600, 32), &now, 1U);
    hold(&p, one(-100, 600, 0), &now, 10U);
    now += 2ULL * S;                       /* head turning, blanked */
    radar_presence_pause(&p, 2ULL * S);
    /* same person, same 608 mm range, about 40 deg further over */
    hold(&p, one(-470, 385, 0), &now, 10U);
    assert(radar_presence_present(&p, now));
    assert(p.reacquired == 1U);
    /* without a head move a jump like that is not followed */
    hold(&p, one(-100, 600, 0), &now, 4U);
    assert(!radar_presence_present(&p, now));
}

/* After a head move a target at a different distance is not taken. */
static void test_reacquire_needs_same_distance(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(-100, 600, 32), &now, 1U);
    hold(&p, one(-100, 600, 0), &now, 5U);
    radar_presence_pause(&p, 1ULL * S);
    hold(&p, one(300, 1100, 0), &now, 4U);   /* the 1 m ghost */
    assert(!radar_presence_present(&p, now));
}

/* The LD2450 lost the seated person and its target slid 80 cm away in
 * 2 s at speed 0 (test3_hour2.log 15:16:44-47): the anchor must stay.
 */
static void test_sliding_ghost_leaves_anchor(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(0, 700, 32), &now, 1U);
    hold(&p, one(0, 700, 0), &now, 5U);
    for (int i = 0; i < 22; ++i) {          /* 2 s, 40 mm per report */
        now += FRAME_US;
        ld2450_report_t r = one((int16_t)(40 * i), (int16_t)(700 + 25 * i), 0);
        radar_presence_feed(&p, &r, now);
    }
    assert(p.anchor_y_mm < 900);            /* left behind */
}

/* The radar loses a still person for 5 s, then reports them at the same
 * spot: present again without them having to move.
 */
static void test_remembered_spot(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(0, 700, 32), &now, 1U);
    hold(&p, one(0, 700, 0), &now, 10U);
    hold(&p, none(), &now, 5U);
    assert(!radar_presence_present(&p, now));
    hold(&p, one(20, 690, 0), &now, 2U);
    assert(radar_presence_present(&p, now));
    /* a still target somewhere else does not count */
    hold(&p, none(), &now, 5U);
    hold(&p, one(500, 1100, 0), &now, 3U);
    assert(!radar_presence_present(&p, now));
}

/* test3_hour3.log 15:33:54: for one report the seated person was not
 * at the anchor and something moved 1.1 m away; it took the anchor.
 */
static void test_one_missed_report_keeps_anchor(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(0, 620, 32), &now, 1U);
    hold(&p, one(0, 620, 0), &now, 10U);
    now += FRAME_US;
    ld2450_report_t r = one(570, 987, 48);   /* only the far mover */
    radar_presence_feed(&p, &r, now);
    hold(&p, one(5, 630, 0), &now, 10U);
    assert(radar_presence_present(&p, now));
    assert(p.anchor_x_mm < 200);
}

/* Leaving: the spot stays empty and the person (moving) takes it after
 * a second, then walks out: gone.
 */
static void test_leave_mover_takes_anchor_after_a_second(void)
{
    radar_presence_cfg_t cfg = make_cfg();
    radar_presence_t p;
    radar_presence_init(&p, &cfg);
    uint64_t now = 10ULL * S;
    hold(&p, one(0, 620, 32), &now, 1U);
    hold(&p, one(0, 620, 0), &now, 10U);
    hold(&p, one(500, 900, 48), &now, 2U);
    assert(p.anchor_x_mm >= 400);
    hold(&p, none(), &now, 4U);
    assert(!radar_presence_present(&p, now));
}

int main(void)
{
    test_nothing_until_movement();
    test_sitting_still_stays_present();
    test_leaving();
    test_far_ghost_ignored();
    test_still_cap();
    test_out_of_zone();
    test_pause();
    test_drift_and_jump();
    test_frozen_reading_drops();
    test_jitter_is_not_frozen();
    test_mover_elsewhere_keeps_seated_anchor();
    test_mover_takes_anchor_when_spot_empty();
    test_reacquire_after_head_turn();
    test_reacquire_needs_same_distance();
    test_sliding_ghost_leaves_anchor();
    test_remembered_spot();
    test_one_missed_report_keeps_anchor();
    test_leave_mover_takes_anchor_after_a_second();
    puts("test_radar_presence: all passed");
    return 0;
}
