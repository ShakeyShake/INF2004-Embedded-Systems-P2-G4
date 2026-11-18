#ifndef TRACKER_H
#define TRACKER_H

/* Radar-driven pan tracking for the base demo. Pure integer logic with no
 * hardware calls, so it is host-tested (pico/tests/test_tracker.c).
 *
 * Every radar report: pick one target, turn it into a bearing, and add
 * it to a window, unless the gimbal is moving or settling (self-motion
 * blanking). Every period: if the window has enough samples, take their
 * median; move only if it is outside the deadband in confirm_windows
 * windows in a row (same side, within the deadband of each other), so a
 * brief lean or a stray reading does not move the head. With no target
 * for a while, return to centre.
 *
 * Angles are in tenths of a degree (ddeg) in pan coordinates: 0 faces
 * the user, positive turns the screen to the user's left.
 */

#include <stdbool.h>
#include <stdint.h>
#include "ld2450.h"

typedef struct {
    int32_t min_range_mm;     /* closer targets are ignored (gimbal head) */
    int32_t max_range_mm;
    int32_t speed_min_cm_s;   /* faster than this counts as moving */
    int32_t radar_sign;       /* +1 or -1: radar x direction vs pan */
    int32_t radar_offset_ddeg;
    /* true: the radar is mounted on the pan head and turns with it, so it
     * measures angles from where the head points. The tracker then adds
     * the head angle given to tracker_set_head(). false: the radar is
     * fixed to the base (original behaviour).
     */
    bool radar_on_head;
    /* > 0: follow only targets that were seen moving. A radar on the
     * head turns every still object into a target after each head move
     * (they stay reported, at speed 0, for 10 s or more), and a still
     * person looks the same. So a target must move in motion_min_reports
     * reports in a row to be followed; after it stops it is followed for
     * motion_arm_us more, within gate_ddeg of where it was last seen.
     * Anything else is ignored. 0 = follow still targets too (original).
     */
    uint32_t motion_arm_us;
    uint32_t motion_min_reports;
    int32_t limit_ddeg;       /* pan clamp */
    int32_t deadband_ddeg;
    uint32_t min_samples;
    uint32_t confirm_windows;  /* windows in a row that must agree */
    uint32_t period_us;
    uint32_t settle_us;       /* blanking after a move ends */
    uint32_t return_us;       /* no target for this long -> centre */
    bool return_enabled;
    /* sensitivity tuning (Olivia Lam). 0 turns each one off = original behaviour */
    int32_t fast_offset_ddeg;  /* shift this big moves after 1 window - big moves shouldn't wait */
    int32_t max_spread_ddeg;   /* window iqr above this = fidgeting, decide nothing */
    int32_t gate_ddeg;         /* stick to the target near the last bearing - ignores arms / passers-by */
    uint32_t lock_us;          /* how long the gate holds with nobody inside it */
    /* after a move the person is often still shuffling - first move lands short and the
     * leftover is under the deadband forever. for follow_up_us after a move, a smaller
     * offset (follow_up_ddeg) is enough to correct
     */
    int32_t follow_up_ddeg;
    uint32_t follow_up_us;
    /* deadband as a sideways distance instead of an angle. the same 15 deg is
     * 13 cm at 50 cm away but 40 cm at 1.5 m - far away it felt dead.
     * > 0: deadband = angle of deadband_mm at the person's distance, never
     * below deadband_min_ddeg. 0 = fixed deadband_ddeg (original)
     */
    int32_t deadband_mm;
    int32_t deadband_min_ddeg;
} tracker_cfg_t;

typedef enum {
    TRACK_HOLD = 0,
    TRACK_MOVE,
    TRACK_RETURN
} tracker_action_t;

#define TRACKER_MAX_SAMPLES 32U  /* readings kept per window */

typedef struct {
    tracker_cfg_t cfg;
    int32_t window[TRACKER_MAX_SAMPLES];  /* bearings in this window */
    int32_t window_y[TRACKER_MAX_SAMPLES];  /* distance of each, for deadband_mm */
    uint32_t count;
    int32_t pending_ddeg;      /* candidate target waiting for confirmation */
    uint32_t streak;           /* consecutive windows agreeing with it */
    uint64_t window_start_us;
    uint64_t last_target_us;
    uint64_t blank_until_us;
    bool returned;
    bool have_target;
    int32_t last_bearing_ddeg;  /* latest picked target, pan coordinates */
    int32_t head_ddeg;          /* where the pan head points (radar_on_head) */
    uint64_t armed_until_us;    /* motion_arm_us: following until then */
    uint32_t moving_streak;     /* reports in a row with a moving target */
    uint32_t ignored_still;     /* reports dropped: nothing had moved */
    int32_t last_x_mm;
    int32_t last_y_mm;
    uint64_t lock_until_us;     /* gate active until then */
    uint64_t follow_up_until_us;
    /* last window, for tuning logs */
    uint32_t last_count;
    int32_t last_median_ddeg;
    int32_t last_spread_ddeg;
    int32_t last_deadband_ddeg;
    uint32_t gated_out;         /* samples dropped by the gate */
    uint32_t spread_skips;      /* windows skipped as too noisy */
    /* Counters for the log */
    uint32_t reports;
    uint32_t samples;
    uint32_t blanked;
    uint32_t moves;
    uint32_t returns;
} tracker_t;

/* atan(|x| / y) in ddeg, signed like x, saturated at 45 deg. y > 0. */
int32_t tracker_bearing_ddeg(int32_t x_mm, int32_t y_mm);

/* Picks the target to follow: in range, |x| < y, moving targets first,
 * then the nearest. Returns false if none qualifies.
 */
bool tracker_pick(const tracker_cfg_t *cfg, const ld2450_report_t *report,
                  ld2450_target_t *out);

void tracker_init(tracker_t *tracker, const tracker_cfg_t *cfg,
                  uint64_t now_us);

/* One radar report. servo_moving: the pan servo is moving right now. */
void tracker_feed(tracker_t *tracker, const ld2450_report_t *report,
                  bool servo_moving, uint64_t now_us);

/* Call often. On TRACK_MOVE or TRACK_RETURN, *target_ddeg is the new pan
 * target. current_ddeg is where the pan servo is now.
 */
tracker_action_t tracker_decide(tracker_t *tracker, int32_t current_ddeg,
                                int32_t *target_ddeg, uint64_t now_us);

/* Where the pan servo points right now (servo_angle). Call on every loop
 * before tracker_feed. Only used when cfg.radar_on_head is set.
 */
void tracker_set_head(tracker_t *tracker, int32_t head_ddeg);
/* Call on every loop while the pan servo is moving: extends blanking to
 * settle_us after the last moving moment, even between radar reports.
 */
void tracker_note_motion(tracker_t *tracker, uint64_t now_us);

/* Restarts the window and the no-target timer (after a manual move). */
void tracker_reset_window(tracker_t *tracker, uint64_t now_us);

#endif
