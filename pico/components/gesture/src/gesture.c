#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/time.h"
#include "event_queue.h"
#include "gesture.h"
#include "gr10_30.h"
#include "health.h"
#include "lockina_config.h"

#define GESTURE_BUS        ((GESTURE_I2C_INDEX == 0) ? i2c0 : i2c1)
#define REPROBE_US         2000000U
#define DIRECTION_MASK     (GR10_UP | GR10_DOWN | GR10_LEFT | GR10_RIGHT \
                            | GR10_FORWARD | GR10_BACKWARD)

typedef enum {
    STEP_READY,     /* next poll reads DATA_READY */
    STEP_GESTURE    /* data is ready: next poll reads the gesture */
} step_t;

static const gr10_t sensor = {GESTURE_BUS, GR10_ADDRESS,
                              GESTURE_I2C_TIMEOUT_US};
static gesture_stats_t stats;
static step_t step;
static uint64_t next_poll_us;
static uint64_t period_us = GESTURE_POLL_MS * 1000ULL;
static int health_id = -1;

static bool probe_and_enable(void)
{
    uint16_t product = 0U;
    stats.present = gr10_probe(&sensor, &product)
        && gr10_enable(&sensor, DIRECTION_MASK);
    stats.product_id = product;
    return stats.present;
}

bool gesture_init(void)
{
    (void)i2c_init(GESTURE_BUS, GESTURE_I2C_HZ);
    gpio_set_function(GESTURE_SDA, GPIO_FUNC_I2C);
    gpio_set_function(GESTURE_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(GESTURE_SDA);
    gpio_pull_up(GESTURE_SCL);
    gpio_init(GESTURE_INT);
    gpio_set_dir(GESTURE_INT, GPIO_IN);
    gpio_pull_up(GESTURE_INT);
    health_id = health_register("gesture");
    bool ok = probe_and_enable();
    if (ok) {
        sleep_ms(50U); /* sensor applies the new mask (boot only) */
    }
    return ok;
}

void gesture_poll(uint64_t now_us)
{
    health_checkin(health_id, now_us);
    if (now_us < next_poll_us) {
        return;
    }
    uint64_t start = time_us_64();
    if (!stats.present) {
        /* Re-probe slowly; a missing sensor NACKs at once. */
        next_poll_us = now_us + REPROBE_US;
        (void)probe_and_enable();
    } else if (step == STEP_READY) {
        uint16_t ready = 0U;
        ++stats.polls;
        if (!gr10_read_u16(&sensor, GR10_REG_DATA_READY, &ready)) {
            ++stats.i2c_errors;
        } else if (ready != 0U) {
            step = STEP_GESTURE;
        }
        next_poll_us = (step == STEP_GESTURE) ? now_us
            : now_us + period_us;
    } else {
        uint16_t mask = 0U;
        if (!gr10_read_u16(&sensor, GR10_REG_GESTURE, &mask)) {
            ++stats.i2c_errors;
        } else if (mask != 0U) {
            ++stats.gestures;
            (void)events_post_simple(EV_GESTURE, mask, 0, 0, now_us);
        }
        step = STEP_READY;
        next_poll_us = now_us + period_us;
    }
    uint32_t took = (uint32_t)(time_us_64() - start);
    if (took > stats.max_poll_us) {
        stats.max_poll_us = took;
    }
}

void gesture_set_period_ms(uint32_t period_ms)
{
    period_us = (uint64_t)period_ms * 1000U;
}

bool gesture_int_level(void)
{
    return gpio_get(GESTURE_INT);
}

gesture_stats_t gesture_stats(void)
{
    return stats;
}

const char *gesture_name(uint16_t mask)
{
    if ((mask & GR10_UP) != 0U)            { return "UP"; }
    if ((mask & GR10_DOWN) != 0U)          { return "DOWN"; }
    if ((mask & GR10_LEFT) != 0U)          { return "LEFT"; }
    if ((mask & GR10_RIGHT) != 0U)         { return "RIGHT"; }
    if ((mask & GR10_FORWARD) != 0U)       { return "FORWARD"; }
    if ((mask & GR10_BACKWARD) != 0U)      { return "BACKWARD"; }
    if ((mask & GR10_CLOCKWISE) != 0U)     { return "CLOCKWISE"; }
    if ((mask & GR10_COUNTERCLOCKWISE) != 0U) { return "COUNTERCLOCKWISE"; }
    if ((mask & GR10_WAVE) != 0U)          { return "WAVE"; }
    if ((mask & GR10_HOVER) != 0U)         { return "HOVER"; }
    return "OTHER";
}

const char *gesture_user_name(uint16_t mask)
{
    switch (mask) {
    case GESTURE_USER_LEFT_TO_RIGHT: return "LEFT_TO_RIGHT";
    case GESTURE_USER_RIGHT_TO_LEFT: return "RIGHT_TO_LEFT";
    case GESTURE_USER_TOP_TO_BOTTOM: return "TOP_TO_BOTTOM";
    case GESTURE_USER_BOTTOM_TO_TOP: return "BOTTOM_TO_TOP";
    default: return "UNMAPPED";
    }
}
