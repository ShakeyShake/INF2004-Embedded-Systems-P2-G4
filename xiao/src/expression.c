/* Expression reaction (Olivia Lam): happy / neutral / upset from the camera.
 *
 * Runs inside the vision cycle, on the same camera frame as the person
 * detector, so it adds no camera traffic:
 *   1. human_face_detect on the half-size frame, biggest face wins
 *   2. that frame's JPEG decoded again at full size, face cropped from it
 *      like the training crops (square, 20% margin, 96x96 grey)
 *   3. expr_equalize, the int8 net (shared/expr_net), expr_decide
 *   4. steadiness: a face only counts as happy/upset once `need` of the
 *      last `of` cycles agree. one odd frame never reaches the Pico
 * Neutral is the default everywhere - no face, a blink, a weak score.
 * Margins and steadiness are live-tunable from the /expr page.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "img_converters.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "app.h"
#include "expr_net.h"
#include "expr_preproc.h"
#include "expression_model_data.h"
#include "face_model.h"

#define FULL_MAX_W        640U
#define FULL_MAX_H        480U
#define DECODE_WAIT_MS    200U
/* training dropped faces under 60 px on 640-wide photos - 30 px at half size */
#define MIN_FACE_HALF_PX  30
#define CROP_SIDE         EXPR_NET_SIDE
#define CROP_PIXELS       (CROP_SIDE * CROP_SIDE)
/* 1: every face crop goes to the console as hex (CROP lines, raw before
 * equalize) - tools/expression/crops_from_log.py turns a log back into
 * pngs for checking or retraining. ~18 KB per face frame, usb only
 */
#define EXPR_DUMP_CROPS   0

QueueHandle_t expression_q;

static SemaphoreHandle_t lock;
static expression_t state;
/* psram, not .bss - wifi and both web servers live on ~26 KB of internal ram */
static uint8_t *crop_web;                 /* last crop, for /expr/crop.bmp */
static uint8_t *crop;
static int8_t *net_in;
static int8_t *scratch;                   /* psram, EXPR_NET_SCRATCH */
static uint16_t *full_buf;                /* psram, 640x480 rgb565 */
static uint8_t history[EXPR_STEADY_MAX];
static uint32_t history_len;
static uint32_t history_pos;
static bool ready;

static const char *const names[EXPR_CLASS_COUNT] = {"happy", "neutral", "upset"};

const char *expression_name(uint8_t label)
{
    return (label < (uint8_t)EXPR_CLASS_COUNT) ? names[label] : "?";
}

expression_t expression_get(void)
{
    expression_t copy = {0};
    if ((lock != NULL) && (xSemaphoreTake(lock, pdMS_TO_TICKS(100)) == pdTRUE)) {
        copy = state;
        xSemaphoreGive(lock);
    }
    return copy;
}

bool expression_crop_copy(uint8_t out[EXPR_CROP_BYTES])
{
    if ((lock == NULL) || (crop_web == NULL)
        || (xSemaphoreTake(lock, pdMS_TO_TICKS(100)) != pdTRUE)) {
        return false;
    }
    bool have = state.faces > 0U;
    memcpy(out, crop_web, CROP_PIXELS);
    xSemaphoreGive(lock);
    return have;
}

void expression_set(int32_t margin_happy, int32_t margin_upset, uint32_t need,
                    uint32_t of)
{
    if (lock == NULL) {
        return;
    }
    if (of < 1U) {
        of = 1U;
    }
    if (of > EXPR_STEADY_MAX) {
        of = EXPR_STEADY_MAX;
    }
    need = (need < 1U) ? 1U : need;
    need = (need > of) ? of : need;
    if (xSemaphoreTake(lock, portMAX_DELAY) == pdTRUE) {
        state.margin_happy = margin_happy;
        state.margin_upset = margin_upset;
        state.need = (uint8_t)need;
        state.of = (uint8_t)of;
        /* new window size - old votes would be counted against the wrong rule */
        history_len = 0U;
        history_pos = 0U;
        xSemaphoreGive(lock);
    }
    printf("EXPR: tuned margin_happy=%" PRId32 " margin_upset=%" PRId32
           " need=%" PRIu32 " of=%" PRIu32 "\n", margin_happy, margin_upset,
           need, of);
}

static uint8_t rgb565_grey(uint16_t p)
{
    uint32_t r = (uint32_t)(p >> 11) & 0x1FU;
    uint32_t g = (uint32_t)(p >> 5) & 0x3FU;
    uint32_t b = (uint32_t)p & 0x1FU;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    /* opencv BGR2GRAY weights in q8 - training used cv2 */
    return (uint8_t)(((77U * r) + (150U * g) + (29U * b) + 128U) >> 8);
}

/* area average of the rect into 96x96 - cv2 INTER_AREA when shrinking,
 * nearest pixel when the rect is smaller than 96 (far-away face)
 */
static void crop_resize(const uint16_t *img, uint32_t img_w, uint32_t x0,
                        uint32_t y0, uint32_t w, uint32_t h)
{
    for (uint32_t oy = 0U; oy < CROP_SIDE; ++oy) {
        uint32_t sy0 = (oy * h) / CROP_SIDE;
        uint32_t sy1 = ((oy + 1U) * h) / CROP_SIDE;
        sy1 = (sy1 <= sy0) ? (sy0 + 1U) : sy1;
        for (uint32_t ox = 0U; ox < CROP_SIDE; ++ox) {
            uint32_t sx0 = (ox * w) / CROP_SIDE;
            uint32_t sx1 = ((ox + 1U) * w) / CROP_SIDE;
            sx1 = (sx1 <= sx0) ? (sx0 + 1U) : sx1;
            uint32_t sum = 0U;
            uint32_t n = 0U;
            for (uint32_t sy = sy0; sy < sy1; ++sy) {
                const uint16_t *row = &img[((y0 + sy) * img_w) + x0];
                for (uint32_t sx = sx0; sx < sx1; ++sx) {
                    sum += rgb565_grey(row[sx]);
                    ++n;
                }
            }
            crop[(oy * CROP_SIDE) + ox] = (uint8_t)((sum + (n / 2U)) / n);
        }
    }
}

static uint8_t clamp_pct(int32_t v, int32_t full)
{
    int32_t p = (full > 0) ? ((v * 100) / full) : 0;
    p = (p < 0) ? 0 : p;
    return (uint8_t)((p > 100) ? 100 : p);
}

static int8_t clamp_i8(int32_t v)
{
    if (v > 127) {
        return 127;
    }
    return (v < -128) ? (int8_t)-128 : (int8_t)v;
}

/* votes in, steady label out. caller holds the lock */
static uint8_t steady(uint8_t label)
{
    uint32_t of = state.of;
    history[history_pos] = label;
    history_pos = (history_pos + 1U) % of;
    if (history_len < of) {
        ++history_len;
    }
    uint32_t votes[EXPR_CLASS_COUNT] = {0U};
    for (uint32_t i = 0U; i < history_len; ++i) {
        ++votes[history[i]];
    }
    if (votes[EXPR_HAPPY] >= state.need) {
        return (uint8_t)EXPR_HAPPY;
    }
    if (votes[EXPR_UPSET] >= state.need) {
        return (uint8_t)EXPR_UPSET;
    }
    return (uint8_t)EXPR_NEUTRAL;
}

void expression_process(const uint8_t *jpeg, size_t jpeg_len,
                        const uint16_t *half, uint16_t width, uint16_t height)
{
    if (!ready) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    face_box_t box = {0};
    int faces = jpeg ? face_model_detect(half, width, height, &box) : 0;
    int32_t fw = (int32_t)box.x1 - (int32_t)box.x0;
    int32_t fh = (int32_t)box.y1 - (int32_t)box.y0;
    bool face = (faces > 0) && (fw >= MIN_FACE_HALF_PX) && (fh >= MIN_FACE_HALF_PX);

    uint32_t fullw = 2U * width;
    uint32_t fullh = 2U * height;
    int8_t scores[EXPR_CLASS_COUNT] = {0};
    uint8_t label = (uint8_t)EXPR_NEUTRAL;
    if (face && ((fullw > FULL_MAX_W) || (fullh > FULL_MAX_H)
                 || !jpeg_decode_rgb565(jpeg, jpeg_len, full_buf, JPG_SCALE_NONE,
                                        DECODE_WAIT_MS))) {
        face = false;   /* decoder busy (photo for the Pico) - skip, never block it */
    }
    if (face) {
        /* square crop, 20% margin each side, clipped at the frame edge -
         * same as crop_face() in expression_core.py, at full resolution
         */
        int32_t side = (((fw > fh) ? fw : fh) * 2 * 7) / 5;
        int32_t cx = ((int32_t)box.x0 + (int32_t)box.x1);       /* x2 = full res */
        int32_t cy = ((int32_t)box.y0 + (int32_t)box.y1);
        int32_t x0 = cx - (side / 2);
        int32_t y0 = cy - (side / 2);
        x0 = (x0 < 0) ? 0 : x0;
        y0 = (y0 < 0) ? 0 : y0;
        int32_t x1 = ((x0 + side) > (int32_t)fullw) ? (int32_t)fullw : (x0 + side);
        int32_t y1 = ((y0 + side) > (int32_t)fullh) ? (int32_t)fullh : (y0 + side);
        crop_resize(full_buf, fullw, (uint32_t)x0, (uint32_t)y0,
                    (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));
#if EXPR_DUMP_CROPS
        printf("CROP %" PRIu32 " ", state.frames);
        for (uint32_t i = 0U; i < CROP_PIXELS; ++i) {
            printf("%02x", crop[i]);
        }
        printf("\n");
#endif
        expr_equalize(crop, CROP_PIXELS);
        for (uint32_t i = 0U; i < CROP_PIXELS; ++i) {
            net_in[i] = (int8_t)((int32_t)crop[i] + EXPR_INPUT_ZERO);
        }
        expr_net_run(net_in, scratch, scores);
    }

    if (xSemaphoreTake(lock, portMAX_DELAY) != pdTRUE) {
        return;
    }
    if (face) {
        int32_t margins[EXPR_CLASS_COUNT] = {state.margin_happy, 0, state.margin_upset};
        label = (uint8_t)expr_decide(scores, EXPR_CLASS_COUNT, EXPR_NEUTRAL_INDEX,
                                     margins);
        memcpy(crop_web, crop, CROP_PIXELS);
        ++state.faces;
        state.box[0] = clamp_pct(box.x0, width);
        state.box[1] = clamp_pct(box.y0, height);
        state.box[2] = clamp_pct(box.x1, width);
        state.box[3] = clamp_pct(box.y1, height);
    }
    uint8_t was = state.stable;
    state.face = face;
    state.label = label;
    for (uint32_t c = 0U; c < (uint32_t)EXPR_CLASS_COUNT; ++c) {
        state.score[c] = scores[c];
    }
    state.d_happy = clamp_i8((int32_t)scores[EXPR_HAPPY] - (int32_t)scores[EXPR_NEUTRAL]);
    state.d_upset = clamp_i8((int32_t)scores[EXPR_UPSET] - (int32_t)scores[EXPR_NEUTRAL]);
    state.stable = steady(label);
    ++state.frames;
    state.last_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    expression_t copy = state;
    xSemaphoreGive(lock);
    (void)xQueueOverwrite(expression_q, &copy);

    printf("EXPR: face=%d found=%d scores=%d,%d,%d d_happy=%d d_upset=%d label=%s stable=%s"
           " (%" PRIu32 " ms)%s\n", face ? 1 : 0, faces, scores[0], scores[1], scores[2],
           copy.d_happy, copy.d_upset, expression_name(label),
           expression_name(copy.stable), copy.last_ms,
           (copy.stable != was) ? " CHANGED" : "");
}

void expression_init(void)
{
    lock = xSemaphoreCreateMutex();
    expression_q = xQueueCreate(1, sizeof(expression_t));
    /* allocated once at start-up (NFR13) */
    scratch = heap_caps_aligned_alloc(4U, EXPR_NET_SCRATCH, MALLOC_CAP_SPIRAM);
    full_buf = heap_caps_malloc(FULL_MAX_W * FULL_MAX_H * 2U, MALLOC_CAP_SPIRAM);
    crop_web = heap_caps_calloc(1U, CROP_PIXELS, MALLOC_CAP_SPIRAM);
    crop = heap_caps_malloc(CROP_PIXELS, MALLOC_CAP_SPIRAM);
    net_in = heap_caps_malloc(CROP_PIXELS, MALLOC_CAP_SPIRAM);
    state.stable = (uint8_t)EXPR_NEUTRAL;
    state.label = (uint8_t)EXPR_NEUTRAL;
    state.margin_happy = EXPR_MARGIN_HAPPY;
    state.margin_upset = EXPR_MARGIN_UPSET;
    state.need = EXPR_STEADY_NEED;
    state.of = EXPR_STEADY_OF;
    if ((lock == NULL) || (expression_q == NULL) || (scratch == NULL)
        || (full_buf == NULL) || (crop_web == NULL) || (crop == NULL)
        || (net_in == NULL)) {
        printf("EXPR: out of memory, expressions off\n");
        return;
    }
    int64_t t0 = esp_timer_get_time();
    if (!face_model_init()) {
        printf("EXPR: face model failed to load, expressions off\n");
        return;
    }
    ready = true;
    printf("EXPR: face model loaded in %lld ms, margins happy=%d upset=%d,"
           " steady %u of %u\n", (long long)((esp_timer_get_time() - t0) / 1000),
           EXPR_MARGIN_HAPPY, EXPR_MARGIN_UPSET, EXPR_STEADY_NEED, EXPR_STEADY_OF);
}
