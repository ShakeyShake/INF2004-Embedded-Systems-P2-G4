#include "servo_math.h"

int32_t servo_clamp_ddeg(const servo_cal_t *cal, int32_t ddeg)
{
    if (ddeg > cal->limit_ddeg) {
        return cal->limit_ddeg;
    }
    if (ddeg < -cal->limit_ddeg) {
        return -cal->limit_ddeg;
    }
    return ddeg;
}

uint16_t servo_ddeg_to_us(const servo_cal_t *cal, int32_t ddeg)
{
    int32_t clamped = servo_clamp_ddeg(cal, ddeg);
    /* Division truncates toward zero, so +x and -x stay symmetric. */
    int32_t us = cal->centre_us
        + (cal->sign * clamped * cal->us_per_deg) / 10;
    if (us < cal->min_us) {
        us = cal->min_us;
    }
    if (us > cal->max_us) {
        us = cal->max_us;
    }
    return (uint16_t)us;
}

void servo_ramp_init(servo_ramp_t *ramp, int32_t start_ddeg,
                     int32_t max_deg_per_s, uint32_t step_ms, bool ease)
{
    int32_t step = (max_deg_per_s * (int32_t)step_ms) / 100;
    ramp->current_ddeg = start_ddeg;
    ramp->target_ddeg = start_ddeg;
    ramp->start_ddeg = start_ddeg;
    ramp->max_step_ddeg = (step < 1) ? 1 : step;
    ramp->ease = ease;
}

void servo_ramp_set_target(servo_ramp_t *ramp, int32_t target_ddeg)
{
    ramp->start_ddeg = ramp->current_ddeg;
    ramp->target_ddeg = target_ddeg;
}

static int32_t abs32(int32_t value)
{
    return (value < 0) ? -value : value;
}

bool servo_ramp_step(servo_ramp_t *ramp)
{
    /* Ease in/out: 25, 50, 75 % speed for the first and last steps. */
    static const int32_t ease_pct[4] = {25, 50, 75, 100};
    int32_t remaining = ramp->target_ddeg - ramp->current_ddeg;

    if (remaining == 0) {
        return false;
    }
    int32_t step = ramp->max_step_ddeg;
    if (ramp->ease) {
        int32_t done = abs32(ramp->current_ddeg - ramp->start_ddeg);
        int32_t near = (done < abs32(remaining)) ? done : abs32(remaining);
        int32_t index = near / ramp->max_step_ddeg;
        step = (ramp->max_step_ddeg * ease_pct[(index > 3) ? 3 : index])
            / 100;
        if (step < 1) {
            step = 1;
        }
    }
    if (abs32(remaining) <= step) {
        ramp->current_ddeg = ramp->target_ddeg;
    } else {
        ramp->current_ddeg += (remaining > 0) ? step : -step;
    }
    return ramp->current_ddeg != ramp->target_ddeg;
}

bool servo_ramp_moving(const servo_ramp_t *ramp)
{
    return ramp->current_ddeg != ramp->target_ddeg;
}
