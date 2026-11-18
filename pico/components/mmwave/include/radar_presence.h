#ifndef RADAR_PRESENCE_H
#define RADAR_PRESENCE_H

/* "Is someone at the desk?" from LD2450 reports. Pure logic, no SDK, so
 * the host tests cover it (pico/tests/test_radar_presence.c).
 *
 * Only targets in the desk zone count (range and side limits).
 *  - A moving target (|speed| >= speed_min) is someone: it sets the
 *    anchor, the spot where they were last seen moving.
 *  - A still target within still_radius_mm of the anchor is the same
 *    person sitting still: it keeps them present and the anchor follows
 *    it. A still target anywhere else never counts, so the still ghost
 *    the head-mounted radar leaves about 1 m away after a head move does
 *    not keep an empty room "present".
 *  - Nothing near the anchor for seen_hold_us: they left, the anchor is
 *    dropped, and only new movement can make them present again.
 *  - Safety cap: present for at most still_max_us after the last
 *    movement, whatever still target is there (0 = no cap).
 *  - Head moves: the radar turns with the head, so after a turn the
 *    person's position in the radar's view moves sideways (about 40 cm
 *    for 40 deg at 60 cm) but their distance does not. After a pause
 *    the anchor moves to the target nearest its old distance, within
 *    reacquire_mm (0 = off). 2026-11-18 test3_hour2.log: a 41 deg turn
 *    left the seated person outside the anchor and started an absence.
 *  - The anchor follows a still target by at most 15 mm per report
 *    (about 16 cm/s), so leaning is followed but a target sliding away (the
 *    LD2450 losing the person and drifting to a reflection 1.8 m away,
 *    test3_hour2.log 15:16:44-47) leaves it behind.
 *  - When the anchor is dropped its spot is remembered for remember_us:
 *    a still target back at that spot re-anchors without new movement,
 *    so a still person the radar lost for a few seconds is found again
 *    (0 = off). A leave was confirmed with the seat empty (no target
 *    there), so this does not delay AWAY.
 *  - Frozen readings: after losing a target the LD2450 keeps reporting
 *    its last position, unchanged to the millimetre. A still target that
 *    repeats exactly for stale_us is that memory, not a person, and
 *    stops counting (0 = off). A real seated person never repeated for
 *    more than 2 s (2026-11-18 logs); frozen ghosts after leaving held
 *    for 10-18 s and delayed AWAY by about a minute.
 *
 * Why (2026-11-18): a seated person read 0 or 8 cm/s nearly all the
 * time, so the old rule (movement in the last 30 s) dropped them 15
 * times in 30 min, longest still stretch 211 s. On leaving, the desk
 * zone was empty within 2 s (away_cover.log).
 */

#include <stdbool.h>
#include <stdint.h>
#include "ld2450.h"

typedef struct {
    int32_t min_range_mm;
    int32_t max_range_mm;
    int32_t side_margin_mm;   /* |x| may exceed y by this */
    int32_t speed_min_cm_s;
    int32_t still_radius_mm;
    uint64_t seen_hold_us;
    uint64_t still_max_us;
    uint64_t stale_us;
    int32_t reacquire_mm;
    uint64_t remember_us;
} radar_presence_cfg_t;

typedef struct {
    radar_presence_cfg_t cfg;
    bool anchored;
    int32_t anchor_x_mm;
    int32_t anchor_y_mm;
    uint64_t held_us;      /* last moving target, or still one at the anchor */
    uint64_t motion_us;    /* last moving target */
    int32_t last_still_x_mm;   /* frozen-reading check */
    int32_t last_still_y_mm;
    uint64_t frozen_since_us;  /* 0 = not repeating */
    bool reacquire;            /* head moved: find the anchor by distance */
    uint64_t lost_us;          /* anchor dropped then; 0 = not remembered */
    uint32_t reacquired;       /* times that worked, for the SUMMARY line */
    /* Per-report diagnostics, for the RADAR log line. */
    uint32_t in_zone;      /* targets in the zone */
    uint32_t moving;       /* ...of which moving */
    uint32_t held_still;   /* ...of which still at the anchor */
    uint32_t frozen;       /* ...of which ignored as frozen */
    int32_t speed_max;     /* fastest |speed| in the zone */
    int32_t zone_x_mm;     /* last in-zone target */
    int32_t zone_y_mm;
} radar_presence_t;

void radar_presence_init(radar_presence_t *p, const radar_presence_cfg_t *cfg);
void radar_presence_feed(radar_presence_t *p, const ld2450_report_t *report,
                         uint64_t now_us);
bool radar_presence_present(const radar_presence_t *p, uint64_t now_us);
/* The radar could not look for this long (head moving): the time does
 * not count against the holds.
 */
void radar_presence_pause(radar_presence_t *p, uint64_t blanked_us);
void radar_presence_clear_diag(radar_presence_t *p);

#endif
