#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ld2450.h"

static const uint8_t example[LD2450_FRAME_SIZE] = {
    0xAA, 0xFF, 0x03, 0x00, 0x0E, 0x03, 0xB1, 0x86,
    0x10, 0x00, 0x40, 0x01, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0x55, 0xCC
};

static unsigned int feed(ld2450_parser_t *parser, const uint8_t *data,
                         size_t length, ld2450_report_t *report)
{
    unsigned int reports = 0U;
    for (size_t index = 0U; index < length; ++index) {
        reports += ld2450_feed(parser, data[index], report) ? 1U : 0U;
    }
    return reports;
}

int main(void)
{
    ld2450_parser_t parser = {0};
    ld2450_report_t report = {0};
    /* Manufacturer's example, including unusual sign encoding. */
    assert(feed(&parser, example, 15U, &report) == 0U);
    assert(feed(&parser, example + 15U, sizeof(example) - 15U, &report) == 1U);
    assert(report.targets[0].present);
    assert(report.targets[0].x_mm == -782);
    assert(report.targets[0].y_mm == 1713);
    assert(report.targets[0].speed_cm_s == -16);
    assert(report.targets[0].resolution_mm == 320U);
    assert(!report.targets[1].present && !report.targets[2].present);
    assert(feed(&parser, example, sizeof(example), &report) == 1U);

    uint8_t empty[LD2450_FRAME_SIZE] = {0xAA, 0xFF, 0x03, 0x00};
    empty[28] = 0x55;
    empty[29] = 0xCC;
    assert(feed(&parser, empty, sizeof(empty), &report) == 1U);
    for (size_t index = 0U; index < LD2450_TARGET_COUNT; ++index) {
        assert(!report.targets[index].present);
    }

    /* Noise, bad footer and truncated reports must not prevent recovery. */
    uint8_t broken[LD2450_FRAME_SIZE];
    memcpy(broken, example, sizeof(broken));
    broken[29] = 0;
    const uint8_t noise[] = {0xAA, 0xAA, 0xFF, 0x42, 0x00};
    assert(feed(&parser, noise, sizeof(noise), &report) == 0U);
    assert(feed(&parser, broken, sizeof(broken), &report) == 0U);
    assert(parser.bad_frames == 1U);
    assert(feed(&parser, example, 13U, &report) == 0U);
    assert(feed(&parser, example, sizeof(example), &report) == 1U);

    /* All three slots, positive speed, and signed magnitude limits. */
    memcpy(broken, example, sizeof(broken));
    for (size_t index = 4U; index < 28U; ++index) {
        broken[index] = 0xFF;
    }
    assert(feed(&parser, broken, sizeof(broken), &report) == 1U);
    for (size_t index = 0U; index < LD2450_TARGET_COUNT; ++index) {
        assert(report.targets[index].present);
        assert(report.targets[index].x_mm == 32767);
        assert(report.targets[index].speed_cm_s == 32767);
        assert(report.targets[index].resolution_mm == 65535U);
    }
    assert(!ld2450_feed(NULL, 0U, &report));
    assert(!ld2450_feed(&parser, 0U, NULL));
    puts("LD2450 parser tests passed.");
    return 0;
}
