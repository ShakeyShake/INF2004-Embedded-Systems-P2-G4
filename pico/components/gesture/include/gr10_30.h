#ifndef GR10_30_H
#define GR10_30_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/i2c.h"

#define GR10_ADDRESS             0x73U
#define GR10_VENDOR_ID           0x3343U
#define GR10_REG_PRODUCT_ID      0x00U
#define GR10_REG_VENDOR_ID       0x01U
#define GR10_REG_DATA_READY      0x06U
#define GR10_REG_GESTURE         0x07U
#define GR10_REG_OBJECT_PRESENT  0x08U
#define GR10_REG_ENABLE          0x09U

#define GR10_UP                  (1U << 0)
#define GR10_DOWN                (1U << 1)
#define GR10_LEFT                (1U << 2)
#define GR10_RIGHT               (1U << 3)
#define GR10_FORWARD             (1U << 4)
#define GR10_BACKWARD            (1U << 5)
#define GR10_CLOCKWISE           (1U << 6)
#define GR10_COUNTERCLOCKWISE    (1U << 7)
#define GR10_WAVE                (1U << 8)
#define GR10_HOVER               (1U << 9)
#define GR10_UNKNOWN             (1U << 10)
#define GR10_CLOCKWISE_CONT      (1U << 14)
#define GR10_COUNTERCLOCK_CONT   (1U << 15)
#define GR10_DIRECTIONS          0x003FU
#define GR10_ROTATIONS           0xC0C0U
#define GR10_VALID_GESTURES      0xC7FFU

typedef struct
{
    i2c_inst_t *bus;
    uint8_t address;
    uint32_t timeout_us;
} gr10_t;

/* Caller owns the bus and configures GPIO and bus frequency. No IRQ needed.
 * Every transfer times out; never call these functions from an ISR.
 * false means transport/argument failure, not "no gesture".
 */
bool gr10_read_u16(const gr10_t *sensor, uint8_t reg, uint16_t *value);
bool gr10_probe(const gr10_t *sensor, uint16_t *product_id);
/* Rejects incompatible wave/rotation and hover/other combinations.
 * Allow 50 ms for the sensor to apply the new mask before polling.
 */
bool gr10_enable(const gr10_t *sensor, uint16_t mask);
/* Success with *gestures == 0 means no event is ready. */
bool gr10_poll(const gr10_t *sensor, uint16_t *gestures);
bool gr10_object_present(const gr10_t *sensor, bool *present);

#endif
