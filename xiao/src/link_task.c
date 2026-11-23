/* Link task: the XIAO end of the Pico-XIAO protocol (shared/lockina_link).
 * Highest application priority; it only touches the UART and queues, so
 * camera work or Wi-Fi can never delay heartbeats or ACKs.
 */
#include <stdio.h>
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "app.h"
#include "lockina_link.h"
#include "lockina_progress.h"
#include "telegram_alert.h"
#include "owner_face.h"

#define LINK_TASK_PRIORITY   (configMAX_PRIORITIES - 3)
#define LINK_STACK           4096
#define STILL_BIT            BIT0
#define STATS_PERIOD_US      10000000ULL
#define UART_TX_BYTES        2048
/* A preview is paced at about 90% of the line rate (10 bits per byte,
 * plus spare for heartbeats and ACKs) and may run at most this far
 * ahead (about 33 ms at 115200), so ACKs and heartbeats never wait long.
 * The UART driver's free-space figure was too cautious: 11 s per preview.
 */
#define THUMB_BYTES_PER_S    (PICO_BAUD / 11U)
#define THUMB_BACKLOG_BYTES  384U

QueueHandle_t capture_q;
QueueHandle_t done_q;
QueueHandle_t thumb_q;
SemaphoreHandle_t thumb_free;

static ll_link_t link;



typedef struct {
    uint32_t episode_id;
    uint8_t req_id;
    uint8_t status;
} notify_result_t;

static QueueHandle_t notify_result_q;

static EventGroupHandle_t motion_bits;
static bool was_up;
static thumb_t thumb;          /* preview being streamed */
static uint32_t thumb_next;    /* next pixel; LL_THUMB_PIXELS = idle */
static uint64_t thumb_t0;
static uint64_t thumb_sent_bytes;

/* ll write callback: the UART driver copies into its TX ring buffer. */
static void on_write(void *ctx, const uint8_t *data, size_t length)
{
    (void)ctx;
    (void)uart_write_bytes(PICO_UART, data, length);
}

static void send_done(uint8_t req_id, uint8_t status, uint32_t bytes)
{
    uint8_t payload[5];
    payload[0] = status;
    ll_put_u32(&payload[1], bytes);
    if (!ll_link_send(&link, LL_CAPTURE_DONE, req_id, payload,
                      sizeof(payload))) {
        printf("LINK: CAPTURE_DONE for req %u not queued (retry slots full)\n",
               req_id);
    }
}

static bool send_notify_status(uint32_t episode_id, uint8_t req_id,
                               uint8_t status)
{
    uint8_t payload[5];
    ll_put_u32(payload, episode_id);
    payload[4] = status;

    return ll_link_send(&link, LL_NOTIFY_STATUS, req_id, payload,
                        sizeof(payload));
}

void link_post_notify_status(uint32_t episode_id,uint8_t req_id,uint8_t status)
{
    const notify_result_t result={episode_id,req_id,status};
    if(notify_result_q) (void)xQueueSend(notify_result_q,&result,portMAX_DELAY);
}

static void on_deliver(void *ctx, const ll_frame_t *frame)
{
    (void)ctx;
    switch (frame->type) {
    case LL_HELLO:
        printf("LINK: HELLO from Pico (protocol %u)\n", frame->payload[0]);
        break;
    case LL_MOTION:
        if (frame->payload[0] != 0U) {
            xEventGroupClearBits(motion_bits, STILL_BIT);
        } else {
            xEventGroupSetBits(motion_bits, STILL_BIT);
        }
        break;
    case LL_NOTIFY_ABSENCE:
    case LL_NOTIFY_SUMMARY: {  /* FR5 alert, or FR26 end-of-session summary */
        ll_progress_t progress;
        if(!ll_progress_decode(&progress,frame->payload,frame->len) || frame->req_id==0U) {
            puts("LINK: invalid progress request, flash both boards from the same package");break;
        }
        uint8_t status=telegram_alert_submit(&progress,frame->req_id,
                                             frame->type==LL_NOTIFY_SUMMARY);
        (void)send_notify_status(progress.episode_id,frame->req_id,status);
        break;
    }
    case LL_FACE:
        if(frame->len==LL_FACE_COMMAND_LEN && frame->payload[0]==1U)
            (void)owner_face_request(frame->payload[1]);
        break;
    case LL_CAPTURE_REQ: {
        capture_req_t req = {frame->req_id};
        if (xQueueSend(capture_q, &req, 0) != pdTRUE) {
            send_done(frame->req_id, LL_CAPTURE_BUSY, 0U);
        }
        break;
    }
    default:
        break;
    }
}

static void on_gave_up(void *ctx, uint8_t type, uint8_t req_id)
{
    (void)ctx;
    printf("LINK: %s req %u not ACKed after retries\n", ll_type_name(type),
           req_id);
}

/* Forwards the latest person detection (best effort, about 1 Hz). */
static void presence_poll(void)
{
    presence_t p;
    if ((presence_q == NULL) || (xQueueReceive(presence_q, &p, 0) != pdTRUE)) {
        return;
    }
    const uint8_t payload[LL_PRESENCE_LEN] = {
        p.present ? 1U : 0U, p.people, p.centre_x, p.height
    };
    (void)ll_link_send(&link, LL_PRESENCE, 0U, payload, sizeof(payload));
}

/* Forwards the latest expression (best effort, once per vision cycle). */
static void expression_poll(void)
{
    expression_t e;
    if ((expression_q == NULL) || (xQueueReceive(expression_q, &e, 0) != pdTRUE)) {
        return;
    }
    const uint8_t payload[LL_EXPRESSION_LEN] = {
        e.face ? 1U : 0U, e.label, e.stable, (uint8_t)e.d_happy, (uint8_t)e.d_upset
    };
    (void)ll_link_send(&link, LL_EXPRESSION, 0U, payload, sizeof(payload));
}

/* Sends preview frames while the UART backlog is small. Never waits. */
static void thumb_poll(uint64_t now)
{
    if (thumb_next >= LL_THUMB_PIXELS) {
        if (xQueueReceive(thumb_q, &thumb, 0) != pdTRUE) {
            return;
        }
        thumb_next = 0U;
        thumb_sent_bytes = 0U;
        thumb_t0 = now;
    }
    uint64_t budget = (((now - thumb_t0) * THUMB_BYTES_PER_S) / 1000000U)
        + THUMB_BACKLOG_BYTES;
    for (;;) {
        if (thumb_sent_bytes >= budget) {
            return;
        }
        uint8_t payload[2U + (2U * LL_THUMB_PER_FRAME)];
        uint32_t count = LL_THUMB_PIXELS - thumb_next;
        if (count > LL_THUMB_PER_FRAME) {
            count = LL_THUMB_PER_FRAME;
        }
        payload[0] = (uint8_t)(thumb_next & 0xFFU);
        payload[1] = (uint8_t)(thumb_next >> 8);
        for (uint32_t i = 0U; i < count; ++i) {
            uint16_t px = thumb.pixels[thumb_next + i];
            payload[2U + (2U * i)] = (uint8_t)(px & 0xFFU);
            payload[3U + (2U * i)] = (uint8_t)(px >> 8);
        }
        (void)ll_link_send(&link, LL_THUMB_DATA, thumb.req_id, payload,
                           (uint8_t)(2U + (2U * count)));
        thumb_next += count;
        thumb_sent_bytes += LL_OVERHEAD + 2U + (2U * count);
        if (thumb_next >= LL_THUMB_PIXELS) {
            printf("THUMB req %u: preview sent in %llu ms\n", thumb.req_id,
                   (unsigned long long)((now - thumb_t0) / 1000U));
            xSemaphoreGive(thumb_free);
            return;
        }
    }
}

static void link_task(void *arg)
{
    (void)esp_task_wdt_add(NULL);
    uint8_t rx[64];
    uint64_t next_stats = (uint64_t)esp_timer_get_time() + STATS_PERIOD_US;
    (void)arg;

    for (;;) {
        /* Short wait so heartbeats and retries stay on time. */
        int n = uart_read_bytes(PICO_UART, rx, sizeof(rx),
                                pdMS_TO_TICKS(10));
        uint64_t now = (uint64_t)esp_timer_get_time();
        if (n > 0) {
            ll_link_rx(&link, rx, (size_t)n, now);
        }
        ll_link_poll(&link, now);
        (void)esp_task_wdt_reset();

        notify_result_t result;
        if (ll_link_is_up(&link) &&
            xQueuePeek(notify_result_q, &result, 0) == pdTRUE &&
            send_notify_status(result.episode_id, result.req_id,
                               result.status)) {
            (void)xQueueReceive(notify_result_q, &result, 0);
        }

        static uint64_t next_identity;
        if(now>=next_identity && ll_link_is_up(&link)) {
            owner_face_state_t owner=owner_face_state();
            uint8_t payload[LL_IDENTITY_LEN]={owner.status,owner.samples,owner.enrolled ? 1U : 0U,1U};
            if(ll_link_send(&link,LL_IDENTITY,0U,payload,sizeof payload)) next_identity=now+2000000ULL;
        }
        capture_done_t done;
        while (xQueueReceive(done_q, &done, 0) == pdTRUE) {
            send_done(done.req_id, done.status, done.jpeg_bytes);
        }
        if (ll_link_is_up(&link)) {
            presence_poll();
            expression_poll();
            thumb_poll(now);
        }
        bool up = ll_link_is_up(&link);
        if (up != was_up) {
            printf("LINK: %s\n", up ? "UP" : "DOWN");
            was_up = up;
        }
        if (now >= next_stats) {
            next_stats = now + STATS_PERIOD_US;
            printf("LINK: %s rx=%lu tx=%lu hb_rx=%lu crc=%lu len=%lu "
                   "skipped=%lu retries=%lu gave_up=%lu dup=%lu\n",
                   up ? "UP" : "down",
                   (unsigned long)link.stats.rx_frames,
                   (unsigned long)link.stats.tx_frames,
                   (unsigned long)link.stats.heartbeats_rx,
                   (unsigned long)link.dec.bad_crc,
                   (unsigned long)link.dec.bad_len,
                   (unsigned long)link.dec.skipped_bytes,
                   (unsigned long)link.stats.retries,
                   (unsigned long)link.stats.gave_up,
                   (unsigned long)link.stats.duplicates);
        }
    }
}

bool motion_active(void)
{
    return (xEventGroupGetBits(motion_bits) & STILL_BIT) == 0U;
}

bool motion_wait_still(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(motion_bits, STILL_BIT, pdFALSE,
                                           pdTRUE,
                                           pdMS_TO_TICKS(timeout_ms));
    return (bits & STILL_BIT) != 0U;
}

void link_start(void)
{
    const uart_config_t cfg = {
        .baud_rate = PICO_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(PICO_UART, 1024, UART_TX_BYTES, 0, NULL,
                                        0));
    ESP_ERROR_CHECK(uart_param_config(PICO_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(PICO_UART, PICO_TX_PIN, PICO_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    notify_result_q = xQueueCreate(4, sizeof(notify_result_t));
    ESP_ERROR_CHECK(notify_result_q != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    capture_q = xQueueCreate(2, sizeof(capture_req_t));
    done_q = xQueueCreate(4, sizeof(capture_done_t));
    thumb_q = xQueueCreate(1, sizeof(thumb_t));
    thumb_free = xSemaphoreCreateBinary();
    xSemaphoreGive(thumb_free);
    thumb_next = LL_THUMB_PIXELS;
    motion_bits = xEventGroupCreate();
    xEventGroupSetBits(motion_bits, STILL_BIT);

    const ll_callbacks_t cb = {on_write, on_deliver, NULL, on_gave_up, NULL};
    ll_link_init(&link, LL_ROLE_XIAO, &cb);
    /* Core 1: Wi-Fi runs on core 0. */
    xTaskCreatePinnedToCore(link_task, "link", LINK_STACK, NULL,
                            LINK_TASK_PRIORITY, NULL, 1);
}
