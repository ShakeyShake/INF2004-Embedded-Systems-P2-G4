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
    /* a still ghost turning up afterwards does not bring them back */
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
    puts("test_radar_presence: all passed");
    return 0;
}
