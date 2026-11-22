#ifndef FACE_MODEL_H
#define FACE_MODEL_H

/* face detector for the expression model: thin C wrapper around esp-dl's
 * human_face_detect (MSR+MNP, int8). integer interface only (AAI04) -
 * float scores stay inside the library, same as person_model.h
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x0;
    int16_t y0;
    int16_t x1;
    int16_t y1;
} face_box_t;

/* loads the model into psram - once at start-up */
bool face_model_init(void);

/* rgb565 little-endian frame. writes the biggest face, returns faces found
 * (0 = none), -1 if the model is not loaded
 */
int face_model_detect(const uint16_t *rgb565, uint16_t width, uint16_t height,
                      face_box_t *biggest);

#ifdef __cplusplus
}
#endif

#endif
