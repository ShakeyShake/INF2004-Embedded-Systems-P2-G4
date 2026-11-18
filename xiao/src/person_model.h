#ifndef PERSON_MODEL_H
#define PERSON_MODEL_H

/* Person detector: a thin C wrapper around Espressif's esp-dl
 * pedestrian_detect model (PICO_S8_V1, int8, 224x224 input, about
 * 115 ms per frame on the ESP32-S3).
 *
 * The interface is integer only (AAI04). esp-dl applies its own score
 * threshold (0.7) and non-maximum suppression inside the library; this
 * wrapper only passes on the boxes, never the float scores.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x0;  /* top-left, pixels of the input frame */
    int16_t y0;
    int16_t x1;  /* bottom-right */
    int16_t y1;
} person_box_t;

/* Loads the model from flash into PSRAM. Call once at start-up. */
bool person_model_init(void);

/* Finds people in an RGB565 (little-endian) frame. Writes up to
 * max_boxes boxes, most confident first, and returns how many people
 * were found (may be more than max_boxes), or -1 if the model is not
 * loaded.
 */
int person_model_detect(const uint16_t *rgb565, uint16_t width,
                        uint16_t height, person_box_t *boxes, int max_boxes);

#ifdef __cplusplus
}
#endif

#endif
