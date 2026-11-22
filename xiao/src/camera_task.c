/* Camera task: answers CAPTURE_REQ from the Pico. */
#include <stdio.h>
#include <string.h>
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "img_converters.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "app.h"
#include "camera_access.h"
#include "lockina_link.h"

#define CAMERA_TASK_PRIORITY 5
#define CAMERA_STACK         4096
#define FRESH_FRAME_TRIES    5U  /* 2 buffered + 1 in progress + margin */
/* The preview is decoded at 1/4 scale, so frames up to VGA fit. */
#define DECODE_MAX_W         160U
#define DECODE_MAX_H         120U

bool camera_ok;

static uint8_t *last_buf;      /* PSRAM, LAST_CAPTURE_BYTES */
static size_t last_len;
static SemaphoreHandle_t last_lock;
static uint16_t *decode_buf;   /* PSRAM, DECODE_MAX_W x DECODE_MAX_H */
static uint16_t *thumb_buf;    /* PSRAM, LL_THUMB_PIXELS */
static SemaphoreHandle_t decode_lock;

bool jpeg_decode_rgb565(const uint8_t *jpeg, size_t length, uint16_t *out,
                        int scale, uint32_t timeout_ms)
{
    if ((decode_lock == NULL)
        || (xSemaphoreTake(decode_lock, pdMS_TO_TICKS(timeout_ms))
            != pdTRUE)) {
        return false;
    }
    bool ok = jpg2rgb565(jpeg, length, (uint8_t *)out,
                         (esp_jpeg_image_scale_t)scale);
    xSemaphoreGive(decode_lock);
    return ok;
}

static void reply(uint8_t req_id, uint8_t status, uint32_t bytes)
{
    capture_done_t done = {req_id, status, bytes};
    (void)xQueueSend(done_q, &done, pdMS_TO_TICKS(100));
}

/* Shrinks the photo for the Pico screen and hands it to the link task.
 * Skipped if the previous preview is still being sent.
 */
static void make_thumb(uint8_t req_id, const camera_fb_t *fb)
{
    uint32_t w = (uint32_t)fb->width / 4U;
    uint32_t h = (uint32_t)fb->height / 4U;
    if ((decode_buf == NULL) || (thumb_buf == NULL) || (w > DECODE_MAX_W)
        || (h > DECODE_MAX_H) || (w == 0U) || (h == 0U)) {
        return;
    }
    if (xSemaphoreTake(thumb_free, 0) != pdTRUE) {
        printf("THUMB req %u: skipped, previous preview still sending\n",
               req_id);
        return;
    }
    int64_t t0 = esp_timer_get_time();
    /* The detector decodes too; it finishes within about 100 ms. */
    if (!jpeg_decode_rgb565(fb->buf, fb->len, decode_buf, JPG_SCALE_4X,
                            1000U)) {
        printf("THUMB req %u: JPEG decode failed\n", req_id);
        xSemaphoreGive(thumb_free);
        return;
    }
    /* Nearest-neighbour resize to LL_THUMB_W x LL_THUMB_H. */
    for (uint32_t y = 0U; y < LL_THUMB_H; ++y) {
        const uint16_t *row = &decode_buf[((y * h) / LL_THUMB_H) * w];
        for (uint32_t x = 0U; x < LL_THUMB_W; ++x) {
            thumb_buf[(y * LL_THUMB_W) + x] = row[(x * w) / LL_THUMB_W];
        }
    }
    const thumb_t thumb = {req_id, thumb_buf};
    (void)xQueueSend(thumb_q, &thumb, 0);
    printf("THUMB req %u: %lux%lu -> %ux%u in %lld ms\n", req_id,
           (unsigned long)w, (unsigned long)h, LL_THUMB_W, LL_THUMB_H,
           (long long)((esp_timer_get_time() - t0) / 1000));
}

static void handle(uint8_t req_id)
{
    int64_t t0 = esp_timer_get_time();

    if (!camera_ok || (last_buf == NULL)) {
        reply(req_id, LL_CAPTURE_CAMERA_FAIL, 0U);
        return;
    }
    bool still = motion_wait_still(MOTION_WAIT_MS);
    /* The driver can hand back frames captured before this point (both
     * frame buffers may already be full), so keep taking frames until one
     * was captured after the gimbal settled. Dropping a fixed number of
     * frames was not enough: P6 got identical JPEG sizes in a row.
     */
    /* The driver stamps each frame with esp_timer_get_time() at its
     * start (cam_hal.c), so compare against the same clock.
     */
    int64_t after_us = esp_timer_get_time();
    camera_fb_t *fb = NULL;
    unsigned int dropped = 0U;
    for (unsigned int tries = 0U; tries < FRESH_FRAME_TRIES; ++tries) {
        fb = camera_frame_take(250U);
        if (fb == NULL) {
            break;
        }
        int64_t frame_us = ((int64_t)fb->timestamp.tv_sec * 1000000)
            + (int64_t)fb->timestamp.tv_usec;
        if (frame_us >= after_us) {
            break;
        }
        camera_frame_put(fb);
        fb = NULL;
        ++dropped;
    }
    if (fb == NULL) {
        printf("CAPTURE req %u: no fresh frame after %u tries\n", req_id,
               dropped);
        reply(req_id, LL_CAPTURE_CAMERA_FAIL, 0U);
        return;
    }
    uint8_t status = LL_CAPTURE_OK;
    uint32_t bytes = (uint32_t)fb->len;
    if (fb->len > LAST_CAPTURE_BYTES) {
        status = LL_CAPTURE_NO_MEMORY;
    } else if (xSemaphoreTake(last_lock, pdMS_TO_TICKS(1000)) != pdTRUE) {
        status = LL_CAPTURE_BUSY;  /* a browser is still downloading */
    } else {
        memcpy(last_buf, fb->buf, fb->len);
        last_len = fb->len;
        xSemaphoreGive(last_lock);
    }
    reply(req_id, status, bytes);
    int64_t took_ms = (esp_timer_get_time() - t0) / 1000;
    if (status == LL_CAPTURE_OK) {
        make_thumb(req_id, fb);
    }
    camera_frame_put(fb);
    printf("CAPTURE req %u: status %u, %lu bytes, %lld ms, %u old frames "
           "dropped%s\n", req_id, status, (unsigned long)bytes,
           (long long)took_ms, dropped,
           still ? "" : " (gimbal still moving after 1.5 s)");
}

static volatile bool capturing;

static void camera_task(void *arg)
{
    capture_req_t req;
    (void)arg;
    for (;;) {
        if (xQueueReceive(capture_q, &req, portMAX_DELAY) == pdTRUE) {
            capturing = true;
            handle(req.req_id);
            capturing = false;
        }
    }
}

bool capture_busy(void)
{
    return capturing || ((capture_q != NULL)
                         && (uxQueueMessagesWaiting(capture_q) > 0U));
}

bool last_capture_get(const uint8_t **data, size_t *length,
                      uint32_t timeout_ms)
{
    if ((last_lock == NULL)
        || (xSemaphoreTake(last_lock, pdMS_TO_TICKS(timeout_ms)) != pdTRUE)) {
        return false;
    }
    if (last_len == 0U) {
        xSemaphoreGive(last_lock);
        return false;
    }
    *data = last_buf;
    *length = last_len;
    return true;
}

void last_capture_put(void)
{
    xSemaphoreGive(last_lock);
}

bool last_capture_store(const uint8_t *jpeg, size_t length)
{
    if ((jpeg == NULL) || (length == 0U) || (length > LAST_CAPTURE_BYTES)
        || (last_buf == NULL) || (last_lock == NULL)
        || (xSemaphoreTake(last_lock, pdMS_TO_TICKS(1000)) != pdTRUE)) {
        return false;
    }
    memcpy(last_buf, jpeg, length);
    last_len = length;
    xSemaphoreGive(last_lock);
    return true;
}

void camera_start(void)
{
    /* Allocated once at start-up (NFR13). */
    last_buf = heap_caps_malloc(LAST_CAPTURE_BYTES, MALLOC_CAP_SPIRAM);
    last_lock = xSemaphoreCreateMutex();
    decode_lock = xSemaphoreCreateMutex();
    decode_buf = heap_caps_malloc(DECODE_MAX_W * DECODE_MAX_H * 2U,
                                  MALLOC_CAP_SPIRAM);
    thumb_buf = heap_caps_malloc(LL_THUMB_PIXELS * 2U, MALLOC_CAP_SPIRAM);
    if (last_buf == NULL) {
        printf("CAPTURE: no PSRAM for the last-capture buffer\n");
    }
    xTaskCreatePinnedToCore(camera_task, "camera", CAMERA_STACK, NULL,
                            CAMERA_TASK_PRIORITY, NULL, 1);
}
