#ifndef CAMERA_ACCESS_H
#define CAMERA_ACCESS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_camera.h"
/* All frame-buffer consumers use this pair. Model inference and uploads never hold it. */
bool camera_access_init(void);
camera_fb_t *camera_frame_take(uint32_t wait_ms);
void camera_frame_put(camera_fb_t *fb);
bool camera_snapshot(uint8_t *out,size_t capacity,size_t *length);
/* Makes this JPEG the one /last.jpg serves (FR27), e.g. the photo taken for
 * an absence alert. Copies it; false if it is too big or a browser is still
 * downloading the previous one for over a second. RAM only, gone on reset.
 */
bool last_capture_store(const uint8_t *jpeg,size_t length);
#endif
