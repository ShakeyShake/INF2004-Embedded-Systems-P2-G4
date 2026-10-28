/* Link task: the XIAO end of the Pico-XIAO protocol (shared/lockina_link).
 * Highest application priority; it only touches the UART and queues, so
 * camera work or Wi-Fi can never delay heartbeats or ACKs.
 */
#include <stdio.h>
#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "app.h"
#include "lockina_link.h"

#define LINK_TASK_PRIORITY   (configMAX_PRIORITIES - 3)
#define LINK_STACK           4096
#define STILL_BIT            BIT0
#define STATS_PERIOD_US      10000000ULL

QueueHandle_t capture_q;
QueueHandle_t done_q;

static ll_link_t link;
static EventGroupHandle_t motion_bits;
static bool was_up;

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

static void link_task(void *arg)
{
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

        capture_done_t done;
        while (xQueueReceive(done_q, &done, 0) == pdTRUE) {
            send_done(done.req_id, done.status, done.jpeg_bytes);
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
    ESP_ERROR_CHECK(uart_driver_install(PICO_UART, 1024, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(PICO_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(PICO_UART, PICO_TX_PIN, PICO_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    capture_q = xQueueCreate(2, sizeof(capture_req_t));
    done_q = xQueueCreate(4, sizeof(capture_done_t));
    motion_bits = xEventGroupCreate();
    xEventGroupSetBits(motion_bits, STILL_BIT);

    const ll_callbacks_t cb = {on_write, on_deliver, NULL, on_gave_up, NULL};
    ll_link_init(&link, LL_ROLE_XIAO, &cb);
    /* Core 1: Wi-Fi runs on core 0. */
    xTaskCreatePinnedToCore(link_task, "link", LINK_STACK, NULL,
                            LINK_TASK_PRIORITY, NULL, 1);
}
