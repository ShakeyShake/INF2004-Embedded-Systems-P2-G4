#include <string.h>
#include "radar_presence.h"

void radar_presence_init(radar_presence_t *p, const radar_presence_cfg_t *cfg)
{
    memset(p, 0, sizeof(*p));
    p->cfg = *cfg;
}

static int32_t iabs(int32_t v)
{
    return (v < 0) ? -v : v;
}

static bool in_zone(const radar_presence_cfg_t *cfg, const ld2450_target_t *t)
{
    return t->present && (t->y_mm >= cfg->min_range_mm)
        && (t->y_mm <= cfg->max_range_mm)
        && (iabs(t->x_mm) <= (t->y_mm + cfg->side_margin_mm));
}

/* About 16 cm/s at 11 reports/s: leaning is followed, a target sliding
 * away at 40 cm/s is not.
 */
#define ANCHOR_STEP_MM 15
/* A target moving elsewhere takes the anchor only after nothing has been
 * at the anchor for this long. One report without the person was enough
 * before: a mover 1.1 m away took the anchor from a seated person
 * (test3_hour3.log 15:33:54, false AWAY at 15:34:07).
 */
#define ANCHOR_STEAL_US 1000000ULL

static int32_t step_toward(int32_t from, int32_t to)
{
    int32_t d = to - from;
    if (d > ANCHOR_STEP_MM) {
        return ANCHOR_STEP_MM;
    }
    if (d < -ANCHOR_STEP_MM) {
        return -ANCHOR_STEP_MM;
    }
    return d;
}

static int32_t isqrt32(int32_t v)
{
    if (v <= 0) {
        return 0;
    }
    int32_t r = v;
    int32_t next = (r + 1) / 2;
    while (next < r) {
        r = next;
        next = (r + (v / r)) / 2;
    }
    return r;
}

static int32_t range_mm(int32_t x, int32_t y)
{
    return isqrt32((x * x) + (y * y));
}

/* After a head move: the person is at the same distance, at a new angle. */
static void reacquire(radar_presence_t *p, const ld2450_report_t *report)
{
    int32_t want = range_mm(p->anchor_x_mm, p->anchor_y_mm);
    const ld2450_target_t *best = NULL;
    int32_t best_diff = 0;
    for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
        const ld2450_target_t *t = &report->targets[i];
        if (!in_zone(&p->cfg, t)) {
            continue;
        }
        int32_t diff = iabs(range_mm(t->x_mm, t->y_mm) - want);
        if ((diff <= p->cfg.reacquire_mm)
            && ((best == NULL) || (diff < best_diff))) {
            best = t;
            best_diff = diff;
        }
    }
    if (best != NULL) {
        p->anchor_x_mm = best->x_mm;
        p->anchor_y_mm = best->y_mm;
        p->reacquire = false;
        ++p->reacquired;
    }
}

void radar_presence_feed(radar_presence_t *p, const ld2450_report_t *report,
                         uint64_t now_us)
{
    if (p->anchored && ((now_us - p->held_us) >= p->cfg.seen_hold_us)) {
        p->anchored = false;   /* nobody near the anchor: they left */
        p->lost_us = now_us;   /* ...or the radar lost them: remember */
    }
    bool have_spot = p->anchored
        || ((p->lost_us != 0U) && (p->cfg.remember_us > 0U)
            && ((now_us - p->lost_us) < p->cfg.remember_us));
    if (!p->anchored) {
        p->reacquire = false;
    } else if (p->reacquire) {
        reacquire(p, report);
    } else {
        /* anchor where it was */
    }
    const ld2450_target_t *still = NULL;   /* still, nearest the anchor */
    int32_t still_d2 = 0;
    const ld2450_target_t *near = NULL;    /* moving, nearest the anchor */
    int32_t near_d2 = 0;
    const ld2450_target_t *mover = NULL;   /* moving, fastest anywhere */
    int32_t mover_speed = 0;
    int32_t r2 = p->cfg.still_radius_mm * p->cfg.still_radius_mm;

    for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
        const ld2450_target_t *t = &report->targets[i];
        if (!in_zone(&p->cfg, t)) {
            continue;
        }
        int32_t speed = iabs(t->speed_cm_s);
        ++p->in_zone;
        p->zone_x_mm = t->x_mm;
        p->zone_y_mm = t->y_mm;
        if (speed > p->speed_max) {
            p->speed_max = speed;
        }
        int32_t d2 = 0;
        bool at_anchor = false;
        if (have_spot) {
            int32_t dx = t->x_mm - p->anchor_x_mm;
            int32_t dy = t->y_mm - p->anchor_y_mm;
            d2 = (dx * dx) + (dy * dy);
            at_anchor = (d2 <= r2);
        }
        if (speed >= p->cfg.speed_min_cm_s) {
            ++p->moving;
            if ((mover == NULL) || (speed > mover_speed)) {
                mover = t;
                mover_speed = speed;
            }
            if (at_anchor && ((near == NULL) || (d2 < near_d2))) {
                near = t;
                near_d2 = d2;
            }
        } else if (at_anchor && ((still == NULL) || (d2 < still_d2))) {
            still = t;
            still_d2 = d2;
        } else {
            /* still target away from the anchor: does not count */
        }
    }

    /* A still target at the anchor stops counting once it has repeated
     * to the millimetre for stale_us: the radar's memory, not a person.
     */
    bool still_ok = false;
    if (still != NULL) {
        bool same = (still->x_mm == p->last_still_x_mm)
            && (still->y_mm == p->last_still_y_mm);
        p->last_still_x_mm = still->x_mm;
        p->last_still_y_mm = still->y_mm;
        if (!same) {
            p->frozen_since_us = 0U;
        } else if (p->frozen_since_us == 0U) {
            p->frozen_since_us = now_us;
        } else {
            /* still repeating */
        }
        still_ok = (p->cfg.stale_us == 0U) || (p->frozen_since_us == 0U)
            || ((now_us - p->frozen_since_us) < p->cfg.stale_us);
        if (!still_ok) {
            ++p->frozen;
        }
    }

    if (mover != NULL) {
        p->motion_us = now_us;   /* someone in the zone moved */
    }
    if (still_ok) {
        /* the person is still at the anchor. Movement elsewhere (an arm,
         * someone walking past) does not move the anchor away from them
         * (2026-11-18 test3_hour.log: someone moving 2 m away, then an
         * arm 27 cm from the body, took the anchor; the seated person,
         * then 34 cm from it, was dropped: false AWAY).
         */
        ++p->held_still;
        p->anchored = true;      /* also: back at a remembered spot */
        p->lost_us = 0U;
        /* follow slow drift: at most ANCHOR_STEP_MM per report */
        p->anchor_x_mm += step_toward(p->anchor_x_mm, still->x_mm);
        p->anchor_y_mm += step_toward(p->anchor_y_mm, still->y_mm);
        p->held_us = now_us;
    } else if (near != NULL) {
        /* the person at the anchor moved: follow them */
        p->frozen_since_us = 0U;
        p->anchored = true;
        p->lost_us = 0U;
        p->anchor_x_mm = near->x_mm;
        p->anchor_y_mm = near->y_mm;
        p->held_us = now_us;
    } else if ((mover != NULL)
               && (!p->anchored
                   || ((now_us - p->held_us) >= ANCHOR_STEAL_US))) {
        /* nobody at the anchor for a second (or no anchor yet): the
         * mover is the one
         */
        p->frozen_since_us = 0U;
        p->anchored = true;
        p->lost_us = 0U;
        p->anchor_x_mm = mover->x_mm;
        p->anchor_y_mm = mover->y_mm;
        p->held_us = now_us;
    } else {
        /* nothing at the anchor in this report */
    }
}

bool radar_presence_present(const radar_presence_t *p, uint64_t now_us)
{
    if ((p->motion_us == 0U) || !p->anchored
        || ((now_us - p->held_us) >= p->cfg.seen_hold_us)) {
        return false;
    }
    return (p->cfg.still_max_us == 0U)
        || ((now_us - p->motion_us) < p->cfg.still_max_us);
}

void radar_presence_pause(radar_presence_t *p, uint64_t blanked_us)
{
    if (p->motion_us != 0U) {
        p->held_us += blanked_us;
        p->motion_us += blanked_us;
    }
    p->reacquire = p->anchored && (p->cfg.reacquire_mm > 0);
}

void radar_presence_clear_diag(radar_presence_t *p)
{
    p->in_zone = 0U;
    p->moving = 0U;
    p->held_still = 0U;
    p->frozen = 0U;
    p->speed_max = 0;
}
