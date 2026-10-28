#ifndef APP_H
#define APP_H

/* LOCKINA XIAO firmware: shared declarations.
 *
 * Tasks (Week 6 Section 3, XIAO side):
 *   link_task   highest priority: UART to the Pico through lockina_link.
 *               Never waits on the camera or Wi-Fi.
 *   camera_task takes CAPTURE_REQ from the link task, waits for MOTION
 *               stop (max 1.5 s), drops one frame, grabs a fresh JPEG,
 *               keeps it as the "last capture" in PSRAM and returns
 *               CAPTURE_DONE through the link task.
 *               Then shrinks the photo to a 120x90 preview, which the
 *               link task streams to the Pico screen (THUMB_DATA).
 *   web server  Belle's pages: / (live view), :81/stream, /capture, plus
 *               /last.jpg (the last photo the Pico asked for).
 * Integer only in team code (Tribunal AAI04).
 */

/* Integer-only check for team code (AAI04). As pragmas, not build flags,
 * so they cover only files that include app.h (always after the ESP-IDF
 * headers they use), never ESP-IDF itself.
 */
#pragma GCC diagnostic error "-Wdouble-promotion"
#pragma GCC diagnostic error "-Wfloat-conversion"
#pragma GCC diagnostic error "-Wextra"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define PICO_UART          UART_NUM_1
#define PICO_TX_PIN        43   /* XIAO D6 -> Pico GP17 */
#define PICO_RX_PIN        44   /* XIAO D7 <- Pico GP16 */
#define PICO_BAUD          115200

#define MOTION_WAIT_MS     1500U  /* wait for the gimbal before a photo */
#define LAST_CAPTURE_BYTES (256U * 1024U)  /* PSRAM; VGA JPEG is ~20-60 KB */

typedef struct {
    uint8_t req_id;
} capture_req_t;

typedef struct {
    uint8_t req_id;
    uint8_t status;      /* ll_capture_status_t */
    uint32_t jpeg_bytes;
} capture_done_t;

typedef struct {
    uint8_t req_id;
    const uint16_t *pixels;  /* LL_THUMB_PIXELS, RGB565 */
} thumb_t;

/* link_task -> camera_task, and back. */
extern QueueHandle_t capture_q;
extern QueueHandle_t done_q;
/* camera_task -> link_task. The link task gives thumb_free back once the
 * preview is sent; the camera task skips the preview while it is taken.
 */
extern QueueHandle_t thumb_q;
extern SemaphoreHandle_t thumb_free;
extern bool camera_ok;

void link_start(void);
/* True while the Pico says the gimbal is moving. */
bool motion_active(void);
/* Blocks until MOTION stop or the timeout; true if the gimbal is still. */
bool motion_wait_still(uint32_t timeout_ms);

void camera_start(void);
/* Gives the last captured JPEG to the web server; call last_capture_put
 * when done. Returns false if there is none or it is busy.
 */
bool last_capture_get(const uint8_t **data, size_t *length,
                      uint32_t timeout_ms);
void last_capture_put(void);

void web_start(void);

#endif
