#ifndef LD2450_H
#define LD2450_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LD2450_FRAME_SIZE 30U
#define LD2450_TARGET_COUNT 3U

typedef struct {
    int16_t x_mm;
    int16_t y_mm;
    int16_t speed_cm_s;
    uint16_t resolution_mm;
    bool present;
} ld2450_target_t;

typedef struct {
    ld2450_target_t targets[LD2450_TARGET_COUNT];
} ld2450_report_t;

/* Zero-initialize before use. No UART or Pico dependencies. */
typedef struct {
    uint8_t bytes[LD2450_FRAME_SIZE];
    size_t used;
    uint32_t bad_frames;
} ld2450_parser_t;

/* Returns true only when a complete, framed report was decoded. */
bool ld2450_feed(ld2450_parser_t *parser, uint8_t byte,
                 ld2450_report_t *report);

#endif
