/* GR10-30 register protocol: DFRobot/DFRobot_GR10_30 (MIT).
 * This transport uses Pico SDK timed I2C calls and reports short transfers.
 */
#include <stddef.h>
#include "gr10_30.h"

static bool valid_sensor(const gr10_t *sensor)
{
    return (sensor != NULL) && (sensor->bus != NULL)
        && (sensor->address > 0U) && (sensor->address < 0x78U)
        && (sensor->timeout_us > 0U);
}

bool gr10_read_u16(const gr10_t *sensor, uint8_t reg, uint16_t *value)
{
    uint8_t bytes[2];

    if (!valid_sensor(sensor) || (value == NULL))
    {
        return false;
    }
    /* Match the manufacturer's STOP between register select and read. */
    int count = i2c_write_timeout_us(sensor->bus, sensor->address,
                                   &reg, 1U, false, sensor->timeout_us);
    if (count != 1)
    {
        return false;
    }
    count = i2c_read_timeout_us(sensor->bus, sensor->address,
                              bytes, 2U, false, sensor->timeout_us);
    if (count != 2)
    {
        return false;
    }
    *value = ((uint16_t)bytes[0] << 8) | bytes[1];
    return true;
}

bool gr10_probe(const gr10_t *sensor, uint16_t *product_id)
{
    uint16_t vendor_id;

    return (product_id != NULL)
        && gr10_read_u16(sensor, GR10_REG_VENDOR_ID, &vendor_id)
        && (vendor_id == GR10_VENDOR_ID)
        && gr10_read_u16(sensor, GR10_REG_PRODUCT_ID, product_id);
}

bool gr10_enable(const gr10_t *sensor, uint16_t mask)
{
    if (!valid_sensor(sensor) || ((mask & ~GR10_VALID_GESTURES) != 0U))
    {
        return false;
    }
    if (((mask & GR10_HOVER) != 0U) && (mask != GR10_HOVER))
    {
        return false;
    }
    if (((mask & GR10_WAVE) != 0U)
        && ((mask & GR10_ROTATIONS) != 0U))
    {
        return false;
    }
    const uint8_t bytes[3] = {
        GR10_REG_ENABLE, (uint8_t)(mask >> 8), (uint8_t)mask
    };
    return i2c_write_timeout_us(sensor->bus, sensor->address,
                               bytes, sizeof(bytes), false,
                               sensor->timeout_us) == (int)sizeof(bytes);
}

bool gr10_poll(const gr10_t *sensor, uint16_t *gestures)
{
    uint16_t ready;

    if (gestures == NULL)
    {
        return false;
    }
    *gestures = 0U;
    if (!gr10_read_u16(sensor, GR10_REG_DATA_READY, &ready))
    {
        return false;
    }
    if (ready == 0U)
    {
        return true;
    }
    return gr10_read_u16(sensor, GR10_REG_GESTURE, gestures);
}

bool gr10_object_present(const gr10_t *sensor, bool *present)
{
    uint16_t state;

    if ((present == NULL)
        || !gr10_read_u16(sensor, GR10_REG_OBJECT_PRESENT, &state))
    {
        return false;
    }
    *present = (state != 0U);
    return true;
}
