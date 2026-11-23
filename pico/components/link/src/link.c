#include <stdio.h>
#include <string.h>
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/uart.h"
#include "event_queue.h"
#include "health.h"
#include "link.h"
#include "lockina_config.h"
#include "ring_buffer.h"

#define LINK_UART       ((LINK_UART_INDEX == 0) ? uart0 : uart1)
#define LINK_IRQ        ((LINK_UART_INDEX == 0) ? UART0_IRQ : UART1_IRQ)
#define DRAIN_PER_POLL  128U

static uint8_t rx_storage[LINK_RX_RING_BYTES];
static uint8_t tx_storage[LINK_TX_RING_BYTES];
static ring_buffer_t rx_ring;
static ring_buffer_t tx_ring;
static ll_link_t ll;
static uint32_t tx_overflow;
static uint32_t rx_bytes;
static bool was_up;
static uint8_t next_req_id = 1U;
static int health_id = -1;
static link_thumb_fn thumb_handler;
static link_presence_t presence = {false, false, 0U, LL_PRESENCE_NO_BOX,
                                   0U, 0U};
static bool presence_seen;
static link_identity_t identity;

static void link_isr(void)
{
    while (uart_is_readable(LINK_UART)) {
        (void)ring_put(&rx_ring, (uint8_t)uart_get_hw(LINK_UART)->dr);
    }
}

/* ll write callback: queue the whole frame or drop it, never wait. */
static void on_write(void *ctx, const uint8_t *data, size_t length)
{
    (void)ctx;
    if (ring_free(&tx_ring) < length) {
        ++tx_overflow;
        return;
    }
    for (size_t index = 0U; index < length; ++index) {
        (void)ring_put(&tx_ring, data[index]);
    }
}

static void on_deliver(void *ctx, const ll_frame_t *frame)
{
    (void)ctx;
    switch (frame->type) {
    case LL_HELLO:
        (void)events_post_simple(EV_LINK_HELLO, frame->payload[1],
                                 frame->payload[0], 0, ll.now_us);
        break;
    case LL_CAPTURE_DONE:
        (void)events_post_simple(EV_CAPTURE_DONE, frame->req_id,
                                 frame->payload[0],
                                 (int32_t)ll_get_u32(&frame->payload[1]),
                                 ll.now_us);
        break;

    case LL_NOTIFY_STATUS: {
        static const char *const status_names[] = {
            "QUEUED", "SENT", "FAILED", "UNCERTAIN"
        };

        if (frame->len != 5U || frame->payload[4] > LL_NOTIFY_UNKNOWN) {
            printf("TELEGRAM: invalid status reply\n");
            break;
        }

        printf("TELEGRAM: episode %lu %s\n",
               (unsigned long)ll_get_u32(frame->payload),
               status_names[frame->payload[4]]);
        (void)events_post_simple(EV_NOTIFY_STATUS, frame->payload[4],
                                 (int32_t)ll_get_u32(frame->payload), frame->req_id,
                                 ll.now_us);
        break;
    }
    case LL_IDENTITY:
        if(frame->len == LL_IDENTITY_LEN && frame->payload[0] <= LL_OWNER_UNAVAILABLE) {
            identity.status=frame->payload[0]; identity.samples=frame->payload[1];
            identity.enrolled=frame->payload[2]!=0U; identity.at_us=ll.now_us;
        }
        break;
    case LL_PRESENCE: {
        if ((frame->len < LL_PRESENCE_LEN) || (frame->payload[0] > 1U)) {
            break;
        }
        bool present = frame->payload[0] != 0U;
        if (!presence_seen || (present != presence.present)) {
            (void)events_post_simple(EV_PRESENCE, present ? 1U : 0U,
                                     (int32_t)frame->payload[1], 0,
                                     ll.now_us);
        }
        presence_seen = true;
        presence.present = present;
        presence.people = frame->payload[1];
        presence.centre_x = frame->payload[2];
        presence.height = frame->payload[3];
        presence.at_us = ll.now_us;
        break;
    }
    case LL_EXPRESSION: {
        static uint8_t expr_stable = LL_EXPR_NEUTRAL;
        if ((frame->len < LL_EXPRESSION_LEN) || (frame->payload[1] > LL_EXPR_UPSET)
            || (frame->payload[2] > LL_EXPR_UPSET)) {
            break;
        }
        uint8_t stable = frame->payload[2];
        if (stable != expr_stable) {
            int32_t lead = (stable == LL_EXPR_UPSET) ? (int32_t)(int8_t)frame->payload[4]
                                                     : (int32_t)(int8_t)frame->payload[3];
            (void)events_post_simple(EV_EXPRESSION, stable,
                                     (int32_t)frame->payload[0], lead, ll.now_us);
            expr_stable = stable;
        }
        break;
    }
    case LL_THUMB_DATA: {
        uint16_t pixels[LL_THUMB_PER_FRAME];
        uint8_t count = 0U;
        if ((thumb_handler == NULL) || (frame->len < 4U)) {
            break;
        }
        uint16_t first = (uint16_t)(frame->payload[0]
                                    | ((uint16_t)frame->payload[1] << 8));
        for (uint8_t i = 2U; ((i + 1U) < frame->len)
             && (count < LL_THUMB_PER_FRAME); i = (uint8_t)(i + 2U)) {
            pixels[count] = (uint16_t)(frame->payload[i]
                                       | ((uint16_t)frame->payload[i + 1U]
                                          << 8));
            ++count;
        }
        thumb_handler(frame->req_id, first, pixels, count);
        break;
    }
    default:
        break;
    }
}

static void on_acked(void *ctx, uint8_t type, uint8_t req_id,
                     uint32_t rtt_us)
{
    (void)ctx;
    (void)req_id;
    if (type == LL_MOTION) {
        (void)events_post_simple(EV_MOTION_ACKED, 0U, (int32_t)rtt_us, 0,
                                 ll.now_us);
    }
}

static void on_gave_up(void *ctx, uint8_t type, uint8_t req_id)
{
    (void)ctx;
    if (type == LL_CAPTURE_REQ) {
        (void)events_post_simple(EV_CAPTURE_FAILED, req_id, 0, 0, ll.now_us);
    }
}

void link_init(void)
{
    (void)ring_init(&rx_ring, rx_storage, sizeof(rx_storage));
    (void)ring_init(&tx_ring, tx_storage, sizeof(tx_storage));
    const ll_callbacks_t cb = {on_write, on_deliver, on_acked, on_gave_up,
                               NULL};
    ll_link_init(&ll, LL_ROLE_PICO, &cb);
    (void)uart_init(LINK_UART, LINK_BAUD);
    uart_set_hw_flow(LINK_UART, false, false);
    uart_set_format(LINK_UART, 8U, 1U, UART_PARITY_NONE);
    uart_set_fifo_enabled(LINK_UART, true);
    gpio_set_function(LINK_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(LINK_RX_PIN, GPIO_FUNC_UART);
    irq_set_exclusive_handler(LINK_IRQ, link_isr);
    irq_set_enabled(LINK_IRQ, true);
    uart_set_irq_enables(LINK_UART, true, false);
    health_id = health_register("link");
}

void link_set_thumb_handler(link_thumb_fn handler)
{
    thumb_handler = handler;
}

void link_poll(uint64_t now_us)
{
    uint8_t chunk[DRAIN_PER_POLL];
    size_t count = 0U;

    while ((count < sizeof(chunk)) && ring_get(&rx_ring, &chunk[count])) {
        ++count;
    }
    rx_bytes += (uint32_t)count;
    if (count > 0U) {
        ll_link_rx(&ll, chunk, count, now_us);
    }
    ll_link_poll(&ll, now_us);

    uint8_t byte;
    while (uart_is_writable(LINK_UART) && ring_get(&tx_ring, &byte)) {
        uart_get_hw(LINK_UART)->dr = byte;
    }

    bool up = ll_link_is_up(&ll);
    if (up != was_up) {
        (void)events_post_simple(up ? EV_LINK_UP : EV_LINK_DOWN, 0U, 0, 0,
                                 now_us);
        was_up = up;
    }
    health_checkin(health_id, now_us);
}

bool link_up(void)
{
    return ll_link_is_up(&ll);
}

bool link_send_motion(bool start)
{
    const uint8_t payload = start ? 1U : 0U;
    return ll_link_send(&ll, LL_MOTION, 0U, &payload, 1U);
}

uint8_t link_request_capture(void)
{
    uint8_t req = next_req_id;
    if (!ll_link_send(&ll, LL_CAPTURE_REQ, req, NULL, 0U)) {
        return 0U;
    }
    next_req_id = (uint8_t)((next_req_id == 255U) ? 1U : next_req_id + 1U);
    return req;
}

static bool send_progress(uint8_t type,const ll_progress_t *progress)
{
    uint8_t payload[LL_PROGRESS_LEN];
    const uint8_t req=next_req_id;
    ll_progress_encode(payload,progress);
    if(!ll_link_send(&ll,type,req,payload,sizeof payload)) return false;
    next_req_id=(uint8_t)(req==255U ? 1U : req+1U);
    return true;
}
bool link_request_notify_progress(const ll_progress_t *progress)
{
    return send_progress(LL_NOTIFY_ABSENCE,progress);
}
bool link_request_notify_summary(const ll_progress_t *progress)
{
    return send_progress(LL_NOTIFY_SUMMARY,progress);
}
bool link_request_notify_absence(uint32_t episode_id)
{
    const ll_progress_t progress={episode_id,0U,0U,0U};
    return link_request_notify_progress(&progress);
}
bool link_face_command(uint8_t command)
{
    const uint8_t payload[2]={1U,command};
    const uint8_t req=next_req_id;
    if(!ll_link_send(&ll,LL_FACE,req,payload,sizeof payload)) return false;
    next_req_id=(uint8_t)(req==255U ? 1U : req+1U);
    return true;
}
link_identity_t link_identity(void) { return identity; }

link_presence_t link_presence(uint64_t now_us)
{
    link_presence_t copy = presence;
    copy.valid = presence_seen && (now_us >= presence.at_us)
        && ((now_us - presence.at_us) < LL_PRESENCE_STALE_US);
    return copy;
}

link_stats_t link_stats(void)
{
    link_stats_t stats;
    stats.rx_bytes = rx_bytes;
    stats.rx_overflow = rx_ring.overflow;
    stats.tx_overflow = tx_overflow;
    stats.bad_crc = ll.dec.bad_crc;
    stats.bad_len = ll.dec.bad_len;
    stats.skipped_bytes = ll.dec.skipped_bytes;
    stats.ll = ll.stats;
    return stats;
}

void link_reset_stats(void)
{
    rx_bytes = 0U;
    rx_ring.overflow = 0U;
    tx_overflow = 0U;
    ll.dec.bad_crc = 0U;
    ll.dec.bad_len = 0U;
    ll.dec.skipped_bytes = 0U;
    memset(&ll.stats, 0, sizeof(ll.stats));
}
