#ifndef SERVO_H
#define SERVO_H

/* SG90 servos on hardware PWM: 50 Hz, 1 us per count, wrap 19999.
 * Ported from Olivia Lam's Arduino servo test. The clock divider is
 * computed in integers from clk_sys at start-up (Tribunal decision).
 * Moves go through a ramp: at most SERVO_MAX_DEG_PER_S, one step per
 * SERVO_STEP_MS. Angles are tenths of a degree from the centre.
 */

#include <stdbool.h>
#include <stdint.h>
#include "servo_math.h"

typedef enum {
    SERVO_PAN = 0,
    SERVO_TILT = 1,
    SERVO_CHANNELS
} servo_channel_t;

typedef struct {
    uint32_t clk_sys_hz;
    uint32_t div_int;
    uint32_t div_frac;   /* sixteenths */
    uint32_t moves;
    uint32_t steps;
} servo_stats_t;

/* Calibration for a channel from lockina_config.h. */
servo_cal_t servo_default_cal(servo_channel_t channel);

void servo_init(void);
/* Starts 50 Hz pulses on pin at the centre of cal. */
void servo_attach(servo_channel_t channel, unsigned int pin,
                  const servo_cal_t *cal);
/* Stops the pulses (the servo goes limp) and frees the pin. */
void servo_detach(servo_channel_t channel);
bool servo_attached(servo_channel_t channel);

void servo_set_target(servo_channel_t channel, int32_t ddeg);
void servo_set_speed(servo_channel_t channel, int32_t deg_per_s);
void servo_set_ease(servo_channel_t channel, bool ease);
/* Sends the pulse now, bypassing the ramp (self-test identification). */
void servo_write_us(servo_channel_t channel, uint16_t pulse_us);

void servo_poll(uint64_t now_us);
bool servo_moving(servo_channel_t channel);
bool servo_any_moving(void);
int32_t servo_angle(servo_channel_t channel);
int32_t servo_target(servo_channel_t channel);
uint16_t servo_pulse(servo_channel_t channel);
servo_stats_t servo_stats(void);

#endif
