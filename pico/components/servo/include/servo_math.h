#ifndef SERVO_MATH_H
#define SERVO_MATH_H

/* Integer servo maths: calibration and the ramp generator. No hardware.
 * Angles are tenths of a degree (ddeg) from the calibrated centre.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int32_t centre_us;
    int32_t us_per_deg;
    int32_t sign;         /* +1 or -1 */
    int32_t limit_ddeg;   /* symmetric clamp around the centre */
    int32_t min_us;       /* absolute pulse limits */
    int32_t max_us;
} servo_cal_t;

int32_t servo_clamp_ddeg(const servo_cal_t *cal, int32_t ddeg);
/* Clamps to the angle limit, then to the absolute pulse limits. */
uint16_t servo_ddeg_to_us(const servo_cal_t *cal, int32_t ddeg);

typedef struct {
    int32_t current_ddeg;
    int32_t target_ddeg;
    int32_t start_ddeg;
    int32_t max_step_ddeg;  /* per step at full speed */
    bool ease;
} servo_ramp_t;

/* max_step = deg_per_s * step_ms / 100 ddeg (at least 1). */
void servo_ramp_init(servo_ramp_t *ramp, int32_t start_ddeg,
                     int32_t max_deg_per_s, uint32_t step_ms, bool ease);
void servo_ramp_set_target(servo_ramp_t *ramp, int32_t target_ddeg);
/* Advances one step. Returns true while still moving after the step. */
bool servo_ramp_step(servo_ramp_t *ramp);
bool servo_ramp_moving(const servo_ramp_t *ramp);

#endif
