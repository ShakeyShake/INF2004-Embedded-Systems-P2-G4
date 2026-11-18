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

void radar_presence_feed(radar_presence_t *p, const ld2450_report_t *report,
                         uint64_t now_us)
{
    if (p->anchored && ((now_us - p->held_us) >= p->cfg.seen_hold_us)) {
        p->anchored = false;   /* nobody near the anchor: they left */
    }
    const ld2450_target_t *still = NULL;
    int32_t still_d2 = 0;
    const ld2450_target_t *mover = NULL;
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
        if (speed >= p->cfg.speed_min_cm_s) {
            ++p->moving;
            if ((mover == NULL) || (speed > mover_speed)) {
                mover = t;
                mover_speed = speed;
            }
        } else if (p->anchored) {
            int32_t dx = t->x_mm - p->anchor_x_mm;
            int32_t dy = t->y_mm - p->anchor_y_mm;
            int32_t d2 = (dx * dx) + (dy * dy);
            if ((d2 <= r2) && ((still == NULL) || (d2 < still_d2))) {
                still = t;
                still_d2 = d2;
            }
        } else {
            /* still target with no anchor: does not count */
        }
    }
    if (mover != NULL) {
        p->frozen_since_us = 0U;
        p->anchored = true;
        p->anchor_x_mm = mover->x_mm;
        p->anchor_y_mm = mover->y_mm;
        p->held_us = now_us;
        p->motion_us = now_us;
    } else if (still != NULL) {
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
        if ((p->cfg.stale_us > 0U) && (p->frozen_since_us != 0U)
            && ((now_us - p->frozen_since_us) >= p->cfg.stale_us)) {
            ++p->frozen;
            return;    /* the radar's memory, not a person */
        }
        ++p->held_still;
        p->anchor_x_mm = still->x_mm;   /* follow slow drift */
        p->anchor_y_mm = still->y_mm;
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
}

void radar_presence_clear_diag(radar_presence_t *p)
{
    p->in_zone = 0U;
    p->moving = 0U;
    p->held_still = 0U;
    p->frozen = 0U;
    p->speed_max = 0;
}
