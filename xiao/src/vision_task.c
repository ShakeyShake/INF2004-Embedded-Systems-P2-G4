/* Vision task: is someone in the room?
 *
 * About once a second: take the newest camera frame, decode it at half
 * size (VGA -> 320x240 RGB565), run the person detector and debounce the
 * answer. The detector misses a frame now and then (someone turning
 * away, bad light), so "present" needs PRESENT_AFTER hits in a row and
 * "absent" needs ABSENT_AFTER misses in a row.
 *
 * Skips a cycle while the gimbal moves (blurred frames, Week 6 rule:
 * the servo is checked before capture) or while the Pico's photo is
 * being taken: photos always go first. Lowest priority on core 1, so
 * the link and camera tasks preempt it.
 */
#include <inttypes.h>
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
#include "person_model.h"
#include "owner_face.h"

#define VISION_TASK_PRIORITY 2
#define VISION_STACK         12288
#define VISION_PERIOD_MS     1000U
#define VISION_MAX_W         320U   /* VGA at 1/2 scale */
#define VISION_MAX_H         240U
#define DECODE_WAIT_MS       200U
#define PRESENT_AFTER        2U     /* about 2 s with someone in view */
#define ABSENT_AFTER         5U     /* about 5 s with nobody in view */
#define MAX_BOXES            ((int)PRESENCE_BOXES)
#define STATS_EVERY          30U    /* cycles between VISION log lines */
/* 1: one SEEN line per cycle (live view on the console). 0 for quiet. */
#define VISION_LOG_EVERY_FRAME 1

QueueHandle_t presence_q;

static presence_t state;
static SemaphoreHandle_t state_lock;
static uint16_t *frame_buf;   /* PSRAM, VISION_MAX_W x VISION_MAX_H */
static uint8_t *expression_jpeg; /* Private copy for same-frame expression inference. */

presence_t presence_get(void)
{
    presence_t copy = {0};
    if ((state_lock != NULL)
        && (xSemaphoreTake(state_lock, pdMS_TO_TICKS(100)) == pdTRUE)) {
        copy = state;
        xSemaphoreGive(state_lock);
    }
    return copy;
}

static void publish(const presence_t *next)
{
    if (xSemaphoreTake(state_lock, portMAX_DELAY) == pdTRUE) {
        state = *next;
        xSemaphoreGive(state_lock);
    }
    (void)xQueueOverwrite(presence_q, next);
}

/* Decodes the newest frame into frame_buf. Returns false to skip. */
static bool grab_frame(uint16_t *width, uint16_t *height, size_t *expression_length)
{
    camera_fb_t *fb = camera_frame_take(250U);
    if (fb == NULL) {
        return false;
    }
    uint32_t w = (uint32_t)fb->width / 2U;
    uint32_t h = (uint32_t)fb->height / 2U;
    bool ok = (fb->format == PIXFORMAT_JPEG) && (w > 0U) && (h > 0U)
        && (w <= VISION_MAX_W) && (h <= VISION_MAX_H)
        && jpeg_decode_rgb565(fb->buf, fb->len, frame_buf, JPG_SCALE_2X,
                              DECODE_WAIT_MS);
    if (ok && expression_jpeg && fb->len <= LAST_CAPTURE_BYTES) {
        memcpy(expression_jpeg, fb->buf, fb->len);
        *expression_length = fb->len;
    }
    /* Return the driver's buffer before inference. */
    camera_frame_put(fb);
    *width = (uint16_t)w;
    *height = (uint16_t)h;
    return ok;
}

/* Fills people, centre_x and height from the biggest box. */
static void describe(presence_t *p, const person_box_t *boxes, int found,
                     uint16_t width, uint16_t height)
{
    p->people = (found > (int)LL_PRESENCE_MAX_PEOPLE)
        ? (uint8_t)LL_PRESENCE_MAX_PEOPLE : (uint8_t)found;
    p->centre_x = (uint8_t)LL_PRESENCE_NO_BOX;
    p->height = 0U;

    int stored = (found < MAX_BOXES) ? found : MAX_BOXES;
    int32_t best_area = -1;
    p->boxes = 0U;
    for (int i = 0; i < stored; ++i) {
        int32_t bw = (int32_t)boxes[i].x1 - (int32_t)boxes[i].x0;
        int32_t bh = (int32_t)boxes[i].y1 - (int32_t)boxes[i].y0;
        if ((bw > 0) && (bh > 0)) {
            uint8_t *b = p->box[p->boxes];
            b[0] = (uint8_t)(((int32_t)boxes[i].x0 * 100) / (int32_t)width);
            b[1] = (uint8_t)(((int32_t)boxes[i].y0 * 100) / (int32_t)height);
            b[2] = (uint8_t)(((int32_t)boxes[i].x1 * 100) / (int32_t)width);
            b[3] = (uint8_t)(((int32_t)boxes[i].y1 * 100) / (int32_t)height);
            ++p->boxes;
        }
        if ((bw <= 0) || (bh <= 0) || ((bw * bh) <= best_area)) {
            continue;
        }
        best_area = bw * bh;
        int32_t cx = ((int32_t)boxes[i].x0 + (int32_t)boxes[i].x1) / 2;
        p->centre_x = (uint8_t)((cx * 100) / (int32_t)width);
        p->height = (uint8_t)((bh * 100) / (int32_t)height);
    }
}

static void vision_task(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    if (!person_model_init()) {
        printf("VISION: person model failed to load, detection off\n");
        vTaskDelete(NULL);
        return;
    }
    printf("VISION: person model loaded in %lld ms, PSRAM free %u\n",
           (long long)((esp_timer_get_time() - t0) / 1000),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    if(!owner_face_init()) puts("IDENTITY: unavailable, generic greeting remains enabled");
    if (expression_jpeg) {
        expression_init();
    } else {
        puts("VISION: expression JPEG buffer unavailable");
    }
    presence_t p = {0};
    p.centre_x = (uint8_t)LL_PRESENCE_NO_BOX;
    p.since_us = esp_timer_get_time();
    uint32_t hits = 0U;
    uint32_t misses = 0U;
    TickType_t wake = xTaskGetTickCount();

    for (;;) {
        if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(VISION_PERIOD_MS)) == pdFALSE) {
            /* The cycle overran the period, so DelayUntil did not block and
             * IDLE1 could starve the task watchdog. Owner recognition now runs
             * in its own task (FR10), so this should not happen; kept as a
             * guard. Block briefly so IDLE1 runs, then re-anchor. */
            vTaskDelay(pdMS_TO_TICKS(10));
            wake = xTaskGetTickCount();
        }

        uint16_t width = 0U;
        uint16_t height = 0U;
        if (!camera_ok || motion_active() || capture_busy()) {
            ++p.skipped;
            continue;
        }
        t0 = esp_timer_get_time();
        size_t expression_length = 0U;
        if (!grab_frame(&width, &height, &expression_length)) {
            ++p.skipped;
            continue;
        }
        person_box_t boxes[MAX_BOXES];
        int found = person_model_detect(frame_buf, width, height, boxes,
                                        MAX_BOXES);
        if (found < 0) {
            ++p.skipped;
            continue;
        }
        int faces=owner_face_process(frame_buf,width,height);
        p.last_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
        ++p.frames;
        describe(&p, boxes, found, width, height);

        /* Faces supplement body detection at close desk distance. */
        if(found==0 && faces>0) p.people=(uint8_t)(faces>(int)LL_PRESENCE_MAX_PEOPLE ? (int)LL_PRESENCE_MAX_PEOPLE : faces);
        if (found > 0 || faces > 0) {
            ++hits;
            misses = 0U;
        } else {
            ++misses;
            hits = 0U;
        }
        bool was = p.present;
        if (!p.present && (hits >= PRESENT_AFTER)) {
            p.present = true;
        } else if (p.present && (misses >= ABSENT_AFTER)) {
            p.present = false;
        } else {
            /* no change */
        }
        if (p.present != was) {
            int64_t now = esp_timer_get_time();
            printf("PERSON: %s after %lld s (people=%u x=%u%% h=%u%%)\n",
                   p.present ? "PRESENT - someone is in the room"
                             : "ABSENT - room is empty",
                   (long long)((now - p.since_us) / 1000000), p.people,
                   p.centre_x, p.height);
            p.since_us = now;
        }
        publish(&p);
        expression_process(expression_length ? expression_jpeg : NULL,
                           expression_length, frame_buf, width, height);

#if VISION_LOG_EVERY_FRAME
        if (p.boxes > 0U) {
            printf("SEEN: %u person(s), biggest x=%u%% h=%u%%, box %u,%u-%u,%u "
                   "(%" PRIu32 " ms) present=%d\n", p.people, p.centre_x,
                   p.height, p.box[0][0], p.box[0][1], p.box[0][2],
                   p.box[0][3], p.last_ms, p.present ? 1 : 0);
        } else {
            printf("SEEN: no body box (%" PRIu32 " ms) present=%d\n", p.last_ms,
                   p.present ? 1 : 0);
        }
#endif
        if ((p.frames % STATS_EVERY) == 0U) {
            printf("VISION: present=%d people=%u frames=%" PRIu32
                   " skipped=%" PRIu32 " last=%" PRIu32 " ms\n",
                   p.present ? 1 : 0, p.people, p.frames, p.skipped,
                   p.last_ms);
        }
    }
}

void vision_start(void)
{
    /* Allocated once at start-up (NFR13). */
    frame_buf = heap_caps_malloc(VISION_MAX_W * VISION_MAX_H * 2U,
                                 MALLOC_CAP_SPIRAM);
    state_lock = xSemaphoreCreateMutex();
    presence_q = xQueueCreate(1, sizeof(presence_t));
    if ((frame_buf == NULL) || (state_lock == NULL) || (presence_q == NULL)) {
        printf("VISION: out of memory, detection off\n");
        return;
    }
    expression_jpeg = heap_caps_malloc(LAST_CAPTURE_BYTES, MALLOC_CAP_SPIRAM);
    state.centre_x = (uint8_t)LL_PRESENCE_NO_BOX;
    /* Core 1 with the camera task; Wi-Fi stays alone on core 0. */
    xTaskCreatePinnedToCore(vision_task, "vision", VISION_STACK, NULL,
                            VISION_TASK_PRIORITY, NULL, 1);
}
