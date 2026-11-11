#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "event_queue.h"
#include "health.h"
#include "lockina_config.h"
#include "servo.h"

#define SERVO_PERIOD_US 20000U  /* 50 Hz */

/* The radar takes its 5V from the V+ pin of this header; its signal pin
 * must never carry a servo pulse.
 */
_Static_assert(SERVO_PAN_PIN != RADAR_POWER_SERVO_HEADER,
               "pan servo pin is the radar power header");
_Static_assert(SERVO_TILT_PIN != RADAR_POWER_SERVO_HEADER,
               "tilt servo pin is the radar power header");

typedef struct {
    bool attached;
    unsigned int pin;
    servo_cal_t cal;
    servo_ramp_t ramp;
    uint16_t pulse_us;
    bool was_moving;
} channel_t;

static channel_t channels[SERVO_CHANNELS];
static servo_stats_t stats;
static uint64_t next_step_us;
static int health_id = -1;

servo_cal_t servo_default_cal(servo_channel_t channel)
{
    servo_cal_t cal;
    cal.min_us = SERVO_PULSE_MIN_US;
    cal.max_us = SERVO_PULSE_MAX_US;
    if (channel == SERVO_PAN) {
        cal.centre_us = SERVO_PAN_CENTRE_US;
        cal.us_per_deg = SERVO_PAN_US_PER_DEG;
        cal.sign = SERVO_PAN_SIGN;
        cal.limit_ddeg = SERVO_PAN_LIMIT_DDEG;
    } else {
        cal.centre_us = SERVO_TILT_CENTRE_US;
        cal.us_per_deg = SERVO_TILT_US_PER_DEG;
        cal.sign = SERVO_TILT_SIGN;
        cal.limit_ddeg = SERVO_TILT_LIMIT_DDEG;
    }
    return cal;
}

void servo_init(void)
{
    /* 1 us per count: divider = clk_sys / 1 MHz in 8.4 fixed point. */
    stats.clk_sys_hz = clock_get_hz(clk_sys);
    uint32_t div16 = (uint32_t)(((uint64_t)stats.clk_sys_hz * 16U)
                                / 1000000U);
    stats.div_int = div16 / 16U;
    stats.div_frac = div16 % 16U;
    if (stats.div_int > 255U) {
        stats.div_int = 255U;
        stats.div_frac = 15U;
    }
    health_id = health_register("servo");
}

static void apply(channel_t *ch)
{
    ch->pulse_us = servo_ddeg_to_us(&ch->cal, ch->ramp.current_ddeg);
    pwm_set_gpio_level(ch->pin, ch->pulse_us);
}

void servo_attach(servo_channel_t channel, unsigned int pin,
                  const servo_cal_t *cal)
{
    channel_t *ch = &channels[channel];
    if (pin == RADAR_POWER_SERVO_HEADER) {
        return; /* radar power header, see lockina_config.h */
    }
    uint slice = pwm_gpio_to_slice_num(pin);

    ch->pin = pin;
    ch->cal = *cal;
    servo_ramp_init(&ch->ramp, 0, SERVO_MAX_DEG_PER_S, SERVO_STEP_MS, true);
    ch->was_moving = false;
    pwm_set_clkdiv_int_frac(slice, (uint8_t)stats.div_int,
                            (uint8_t)stats.div_frac);
    pwm_set_wrap(slice, (uint16_t)(SERVO_PERIOD_US - 1U));
    gpio_set_function(pin, GPIO_FUNC_PWM);
    apply(ch);
    pwm_set_enabled(slice, true);
    ch->attached = true;
}

void servo_detach(servo_channel_t channel)
{
    channel_t *ch = &channels[channel];
    if (!ch->attached) {
        return;
    }
    pwm_set_gpio_level(ch->pin, 0U);
    gpio_init(ch->pin);
    gpio_set_dir(ch->pin, GPIO_IN);
    ch->attached = false;
}

bool servo_attached(servo_channel_t channel)
{
    return channels[channel].attached;
}

void servo_set_target(servo_channel_t channel, int32_t ddeg)
{
    channel_t *ch = &channels[channel];
    int32_t target = servo_clamp_ddeg(&ch->cal, ddeg);
    if (target != ch->ramp.target_ddeg) {
        servo_ramp_set_target(&ch->ramp, target);
        ++stats.moves;
    }
}

void servo_set_speed(servo_channel_t channel, int32_t deg_per_s)
{
    servo_ramp_t *ramp = &channels[channel].ramp;
    int32_t step = (deg_per_s * (int32_t)SERVO_STEP_MS) / 100;
    ramp->max_step_ddeg = (step < 1) ? 1 : step;
}

void servo_set_ease(servo_channel_t channel, bool ease)
{
    channels[channel].ramp.ease = ease;
}

void servo_write_us(servo_channel_t channel, uint16_t pulse_us)
{
    channel_t *ch = &channels[channel];
    if (!ch->attached) {
        return;
    }
    if (pulse_us < SERVO_PULSE_MIN_US) {
        pulse_us = SERVO_PULSE_MIN_US;
    }
    if (pulse_us > SERVO_PULSE_MAX_US) {
        pulse_us = SERVO_PULSE_MAX_US;
    }
    ch->pulse_us = pulse_us;
    pwm_set_gpio_level(ch->pin, pulse_us);
}

void servo_poll(uint64_t now_us)
{
    health_checkin(health_id, now_us);
    if (now_us < next_step_us) {
        return;
    }
    next_step_us = now_us + (SERVO_STEP_MS * 1000ULL);
    for (unsigned int index = 0U; index < SERVO_CHANNELS; ++index) {
        channel_t *ch = &channels[index];
        if (!ch->attached) {
            continue;
        }
        bool moving = servo_ramp_moving(&ch->ramp);
        if (moving) {
            (void)servo_ramp_step(&ch->ramp);
            apply(ch);
            ++stats.steps;
        }
        if (ch->was_moving && !servo_ramp_moving(&ch->ramp)) {
            (void)events_post_simple(EV_SERVO_SETTLED, (uint16_t)index,
                                     ch->ramp.current_ddeg, 0, now_us);
        }
        ch->was_moving = servo_ramp_moving(&ch->ramp);
    }
}

bool servo_moving(servo_channel_t channel)
{
    return channels[channel].attached
        && servo_ramp_moving(&channels[channel].ramp);
}

bool servo_any_moving(void)
{
    for (unsigned int index = 0U; index < SERVO_CHANNELS; ++index) {
        if (servo_moving((servo_channel_t)index)) {
            return true;
        }
    }
    return false;
}

int32_t servo_angle(servo_channel_t channel)
{
    return channels[channel].ramp.current_ddeg;
}

int32_t servo_target(servo_channel_t channel)
{
    return channels[channel].ramp.target_ddeg;
}

uint16_t servo_pulse(servo_channel_t channel)
{
    return channels[channel].pulse_us;
}

servo_stats_t servo_stats(void)
{
    return stats;
}
