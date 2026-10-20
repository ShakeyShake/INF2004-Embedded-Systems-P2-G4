#include <string.h>
#include "ld2450.h"

static uint16_t read_le16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

static int16_t read_signed(const uint8_t *bytes)
{
    uint16_t raw = read_le16(bytes);
    int16_t magnitude = (int16_t)(raw & 0x7FFFU);
    /* LD2450 uses bit 15 set for positive, clear for negative. */
    return (raw & 0x8000U) != 0U ? magnitude : (int16_t)-magnitude;
}

bool ld2450_feed(ld2450_parser_t *parser, uint8_t byte,
                 ld2450_report_t *report)
{
    static const uint8_t header[] = {0xAAU, 0xFFU, 0x03U, 0x00U};
    if ((parser == NULL) || (report == NULL)) {
        return false;
    }
    if (parser->used == LD2450_FRAME_SIZE) {
        memmove(parser->bytes, parser->bytes + 1, LD2450_FRAME_SIZE - 1U);
        --parser->used;
    }
    parser->bytes[parser->used++] = byte;
    if ((parser->used != LD2450_FRAME_SIZE)
        || (memcmp(parser->bytes, header, sizeof(header)) != 0)) {
        return false;
    }
    if ((parser->bytes[28] != 0x55U) || (parser->bytes[29] != 0xCCU)) {
        ++parser->bad_frames;
        return false;
    }
    for (size_t index = 0U; index < LD2450_TARGET_COUNT; ++index) {
        const uint8_t *data = parser->bytes + 4U + index * 8U;
        ld2450_target_t *target = &report->targets[index];
        target->x_mm = read_signed(data);
        target->y_mm = read_signed(data + 2U);
        target->speed_cm_s = read_signed(data + 4U);
        target->resolution_mm = read_le16(data + 6U);
        /* The manufacturer represents an absent target with eight zeros. */
        target->present = false;
        for (size_t offset = 0U; offset < 8U; ++offset) {
            target->present = target->present || (data[offset] != 0U);
        }
    }
    parser->used = 0U;
    return true;
}
