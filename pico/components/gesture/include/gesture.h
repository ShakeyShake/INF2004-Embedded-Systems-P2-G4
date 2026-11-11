#ifndef GESTURE_H
#define GESTURE_H

/* GR10-30 gesture sensor on I2C1, polled every GESTURE_POLL_MS.
 * One I2C register read per poll keeps each call under the loop budget.
 * Posts EV_GESTURE with arg = GR10 gesture bit mask.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool present;
    uint16_t product_id;
    uint32_t polls;
    uint32_t gestures;
    uint32_t i2c_errors;
    uint32_t max_poll_us;
} gesture_stats_t;

/* Probes and enables the sensor (blocking, boot time only). */
bool gesture_init(void);
void gesture_poll(uint64_t now_us);
/* Raw INT pin level, for confirming polarity (A11). */
bool gesture_int_level(void);
/* Default GESTURE_POLL_MS; self-test P5 polls faster to stress I2C. */
void gesture_set_period_ms(uint32_t period_ms);
gesture_stats_t gesture_stats(void);
const char *gesture_name(uint16_t mask);
/* User's hand direction for this mounting; UNMAPPED for other masks. */
const char *gesture_user_name(uint16_t mask);

#endif
