#ifndef TRACKER_CONFIG_H
#define TRACKER_CONFIG_H

/* tracker_cfg_t from lockina_config.h - one place, every app gets the same tuning.
 * kept out of tracker.c so the tracker stays host-testable without the config
 */

#include "lockina_config.h"
#include "tracker.h"

static inline tracker_cfg_t lockina_tracker_cfg(void)
{
    tracker_cfg_t cfg;
    cfg.min_range_mm = MIN_RANGE_MM;
    cfg.max_range_mm = MAX_RANGE_MM;
    cfg.speed_min_cm_s = SPEED_MIN_CM_S;
    cfg.radar_sign = RADAR_TO_PAN_SIGN;
    cfg.radar_offset_ddeg = RADAR_TO_PAN_OFFSET_DDEG;
    cfg.radar_on_head = (RADAR_ON_HEAD != 0);
    cfg.motion_arm_us = TRACK_MOTION_ARM_MS * 1000U;
    cfg.motion_min_reports = TRACK_MOTION_MIN_REPORTS;
    cfg.limit_ddeg = SERVO_PAN_LIMIT_DDEG;
    cfg.deadband_ddeg = TRACK_DEADBAND_DDEG;
    cfg.min_samples = TRACK_MIN_SAMPLES;
    cfg.confirm_windows = TRACK_CONFIRM_WINDOWS;
    cfg.period_us = TRACK_PERIOD_MS * 1000U;
    cfg.settle_us = SETTLE_MS * 1000U;
    cfg.return_us = RETURN_CENTRE_MS * 1000U;
    cfg.return_enabled = (RETURN_CENTRE_ENABLED != 0);
    cfg.fast_offset_ddeg = TRACK_FAST_OFFSET_DDEG;
    cfg.max_spread_ddeg = TRACK_MAX_SPREAD_DDEG;
    cfg.gate_ddeg = TRACK_GATE_DDEG;
    cfg.lock_us = TRACK_LOCK_MS * 1000U;
    cfg.follow_up_ddeg = TRACK_FOLLOW_UP_DDEG;
    cfg.follow_up_us = TRACK_FOLLOW_UP_MS * 1000U;
    cfg.deadband_mm = TRACK_DEADBAND_MM;
    cfg.deadband_min_ddeg = TRACK_DEADBAND_MIN_DDEG;
    return cfg;
}

#endif /* TRACKER_CONFIG_H */
