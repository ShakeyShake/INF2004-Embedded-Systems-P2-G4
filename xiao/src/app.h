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
 *   vision_task lowest priority: about once a second, while the gimbal
 *               is still, runs the person detector (esp-dl
 *               pedestrian_detect) on a 320x240 frame, debounces it into
 *               "someone is in the room" and hands it to the link task
 *               (PRESENCE). Photos for the Pico always go first.
 *   web server  Belle's pages: / (live view), :81/stream, /capture, plus
 *               /last.jpg (the last photo the Pico asked for) and
 *               /presence (JSON).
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
/* True while a Pico photo request is queued or being taken. */
bool capture_busy(void);

/* The JPEG decoder in esp32-camera (jpg2rgb565) uses one static work
 * buffer, so only one task may decode at a time. Returns false if the
 * decoder stayed busy for timeout_ms or the JPEG is bad.
 */
bool jpeg_decode_rgb565(const uint8_t *jpeg, size_t length, uint16_t *out,
                        int scale, uint32_t timeout_ms);

#define PRESENCE_BOXES 4U

/* Person detection result, debounced (vision_task.c). */
typedef struct {
    bool present;        /* someone is in the room */
    uint8_t people;      /* people in the last frame */
    uint8_t centre_x;    /* % of width, LL_PRESENCE_NO_BOX if nobody */
    uint8_t height;      /* % of height of the biggest person */
    uint8_t boxes;       /* entries used in box (live view overlay) */
    uint8_t box[PRESENCE_BOXES][4];  /* x0, y0, x1, y1 in % of frame */
    uint32_t frames;     /* detection cycles run */
    uint32_t skipped;    /* cycles skipped: gimbal moving or camera busy */
    uint32_t last_ms;    /* decode + inference time of the last cycle */
    int64_t since_us;    /* when present last changed */
} presence_t;

/* vision_task -> link_task: the latest result only (length 1). */
extern QueueHandle_t presence_q;

void vision_start(void);
/* Copy of the latest result, for the web page. */
presence_t presence_get(void);

/* Expression reaction (expression.c, Olivia Lam). runs inside the vision
 * cycle on the same frame. steady label = `need` of the last `of` cycles
 */
#define EXPR_STEADY_MAX   8U
#define EXPR_STEADY_NEED  2U   /* about 2-3 s of an obvious face at 1 Hz */
#define EXPR_STEADY_OF    3U
#define EXPR_CROP_BYTES   (96U * 96U)

typedef struct {
    bool face;
    uint8_t label;        /* this cycle, after the margins (0 happy, 1 neutral, 2 upset) */
    uint8_t stable;       /* after the steadiness vote - what the Pico reacts to */
    int8_t score[3];      /* raw model outputs */
    int8_t d_happy;       /* happy minus neutral, compare with margin_happy */
    int8_t d_upset;
    uint8_t box[4];       /* face, % of frame */
    int32_t margin_happy;
    int32_t margin_upset;
    uint8_t need;
    uint8_t of;
    uint32_t frames;
    uint32_t faces;
    uint32_t last_ms;
} expression_t;

/* expression.c -> link_task: the latest result only (length 1) */
extern QueueHandle_t expression_q;

void expression_init(void);
void expression_process(const uint8_t *jpeg, size_t jpeg_len,
                        const uint16_t *half, uint16_t width, uint16_t height);
expression_t expression_get(void);
/* last 96x96 grey crop the model saw. false if no face yet */
bool expression_crop_copy(uint8_t out[EXPR_CROP_BYTES]);
void expression_set(int32_t margin_happy, int32_t margin_upset, uint32_t need,
                    uint32_t of);
const char *expression_name(uint8_t label);

void web_start(void);

#endif
