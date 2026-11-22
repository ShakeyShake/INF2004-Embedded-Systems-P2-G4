#include <string.h>
#include "lockina_link.h"

/* ---- Layer 1 --------------------------------------------------------- */

uint16_t ll_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;

    for (size_t index = 0U; index < length; ++index) {
        crc ^= (uint16_t)((uint16_t)data[index] << 8);
        for (unsigned int bit = 0U; bit < 8U; ++bit) {
            if ((crc & 0x8000U) != 0U) {
                crc = (uint16_t)((uint16_t)(crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

size_t ll_encode(const ll_frame_t *frame, uint8_t out[LL_MAX_FRAME])
{
    if ((frame == NULL) || (out == NULL) || (frame->len > LL_MAX_PAYLOAD)) {
        return 0U;
    }
    out[0] = LL_START_BYTE;
    out[1] = frame->len;
    out[2] = frame->type;
    out[3] = frame->seq;
    out[4] = frame->req_id;
    memcpy(&out[5], frame->payload, frame->len);
    size_t body = 4U + (size_t)frame->len;
    uint16_t crc = ll_crc16(&out[1], body);
    out[1U + body] = (uint8_t)(crc & 0xFFU);
    out[2U + body] = (uint8_t)(crc >> 8);
    return (size_t)frame->len + LL_OVERHEAD;
}

static void drop_front(ll_decoder_t *dec, size_t count)
{
    memmove(dec->buf, &dec->buf[count], dec->used - count);
    dec->used -= count;
}

unsigned int ll_decode_byte(ll_decoder_t *dec, uint8_t byte,
                            ll_frame_cb_t on_frame, void *ctx)
{
    unsigned int delivered = 0U;

    if (dec == NULL) {
        return 0U;
    }
    /* used never exceeds LL_MAX_FRAME - 1 here: a full buffer always
     * holds enough bytes to accept or reject the frame at its start.
     */
    dec->buf[dec->used++] = byte;
    for (;;) {
        size_t start = 0U;
        while ((start < dec->used) && (dec->buf[start] != LL_START_BYTE)) {
            ++start;
        }
        dec->skipped_bytes += (uint32_t)start;
        drop_front(dec, start);
        if (dec->used < 2U) {
            break;
        }
        if (dec->buf[1] > LL_MAX_PAYLOAD) {
            ++dec->bad_len;
            drop_front(dec, 1U);
            continue;
        }
        size_t need = (size_t)dec->buf[1] + LL_OVERHEAD;
        if (dec->used < need) {
            break;
        }
        size_t body = need - 3U;
        uint16_t crc = ll_crc16(&dec->buf[1], body);
        uint16_t got = (uint16_t)dec->buf[1U + body]
            | (uint16_t)((uint16_t)dec->buf[2U + body] << 8);
        if (crc != got) {
            ++dec->bad_crc;
            drop_front(dec, 1U);
            continue;
        }
        ll_frame_t frame;
        frame.len = dec->buf[1];
        frame.type = dec->buf[2];
        frame.seq = dec->buf[3];
        frame.req_id = dec->buf[4];
        memset(frame.payload, 0, sizeof(frame.payload));
        memcpy(frame.payload, &dec->buf[5], frame.len);
        drop_front(dec, need);
        ++delivered;
        if (on_frame != NULL) {
            on_frame(ctx, &frame);
        }
    }
    return delivered;
}

/* ---- Helpers --------------------------------------------------------- */

void ll_put_u32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value & 0xFFU);
    out[1] = (uint8_t)((value >> 8) & 0xFFU);
    out[2] = (uint8_t)((value >> 16) & 0xFFU);
    out[3] = (uint8_t)((value >> 24) & 0xFFU);
}

uint32_t ll_get_u32(const uint8_t *in)
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8)
        | ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

bool ll_type_needs_ack(uint8_t type)
{
    switch (type) {
    case LL_MODE_REQ:
    case LL_MOTION:
    case LL_NOTIFY_ABSENCE:
    case LL_NOTIFY_SUMMARY:
    case LL_FACE:
    case LL_IDENTITY:
    case LL_NOTIFY_STATUS:
    case LL_CAPTURE_REQ:
    case LL_CAPTURE_DONE:
        return true;
    default:
        return false;
    }
}

const char *ll_type_name(uint8_t type)
{
    switch (type) {
    case LL_HELLO:          return "HELLO";
    case LL_HEARTBEAT:      return "HEARTBEAT";
    case LL_ACK:            return "ACK";
    case LL_MODE_REQ:       return "MODE_REQ";
    case LL_EXPR_REQ:       return "EXPR_REQ";
    case LL_MOTION:         return "MOTION";
    case LL_NOTIFY_ABSENCE: return "NOTIFY_ABSENCE";
    case LL_NOTIFY_SUMMARY: return "NOTIFY_SUMMARY";
    case LL_FACE:           return "FACE";
    case LL_IDENTITY:       return "IDENTITY";
    case LL_EXPRESSION:     return "EXPRESSION";
    case LL_SKIPPED:        return "SKIPPED";
    case LL_NOTIFY_STATUS:  return "NOTIFY_STATUS";
    case LL_PRESENCE:       return "PRESENCE";
    case LL_CAPTURE_REQ:    return "CAPTURE_REQ";
    case LL_CAPTURE_DONE:   return "CAPTURE_DONE";
    case LL_THUMB_DATA:     return "THUMB_DATA";
    default:                return "UNKNOWN";
    }
}

/* ---- Layer 2 --------------------------------------------------------- */

void ll_link_init(ll_link_t *link, ll_role_t role, const ll_callbacks_t *cb)
{
    memset(link, 0, sizeof(*link));
    link->role = role;
    if (cb != NULL) {
        link->cb = *cb;
    }
}

static void raw_write(ll_link_t *link, const uint8_t *bytes, size_t length)
{
    if (link->cb.write != NULL) {
        link->cb.write(link->cb.ctx, bytes, length);
    }
    ++link->stats.tx_frames;
}

static bool send_frame(ll_link_t *link, uint8_t type, uint8_t req_id,
                       const uint8_t *payload, uint8_t length)
{
    if ((length > LL_MAX_PAYLOAD) || ((length > 0U) && (payload == NULL))) {
        return false;
    }
    ll_pending_t *slot = NULL;
    if (ll_type_needs_ack(type)) {
        for (size_t index = 0U; index < LL_PENDING_SLOTS; ++index) {
            if (!link->pending[index].used) {
                slot = &link->pending[index];
                break;
            }
        }
        if (slot == NULL) {
            ++link->stats.pending_full;
            return false;
        }
    }
    ll_frame_t frame;
    frame.type = type;
    frame.seq = link->tx_seq++;
    frame.req_id = req_id;
    frame.len = length;
    if (length > 0U) {
        memcpy(frame.payload, payload, length);
    }
    uint8_t bytes[LL_MAX_FRAME];
    size_t count = ll_encode(&frame, bytes);
    raw_write(link, bytes, count);
    if (slot != NULL) {
        slot->used = true;
        slot->type = type;
        slot->seq = frame.seq;
        slot->req_id = req_id;
        slot->retries = 0U;
        slot->length = (uint8_t)count;
        memcpy(slot->bytes, bytes, count);
        slot->first_us = link->now_us;
        slot->next_us = link->now_us + LL_RETRY_US;
    }
    return true;
}

bool ll_link_send(ll_link_t *link, uint8_t type, uint8_t req_id,
                  const uint8_t *payload, uint8_t length)
{
    if ((link == NULL) || (type == LL_ACK)) {
        return false;
    }
    return send_frame(link, type, req_id, payload, length);
}

static void send_hello(ll_link_t *link)
{
    const uint8_t payload[2] = {LL_PROTOCOL_VERSION, (uint8_t)link->role};
    (void)send_frame(link, LL_HELLO, 0U, payload, sizeof(payload));
}

static void send_heartbeat(ll_link_t *link)
{
    uint8_t payload[4];
    ll_put_u32(payload, (uint32_t)(link->now_us / 1000000U));
    (void)send_frame(link, LL_HEARTBEAT, 0U, payload, sizeof(payload));
}

void ll_link_poll(ll_link_t *link, uint64_t now_us)
{
    link->now_us = now_us;
    if (!link->hello_sent) {
        send_hello(link);
        link->hello_sent = true;
        link->next_heartbeat_us = now_us + LL_HEARTBEAT_US;
    }
    if (now_us >= link->next_heartbeat_us) {
        send_heartbeat(link);
        link->next_heartbeat_us = now_us + LL_HEARTBEAT_US;
    }
    for (size_t index = 0U; index < LL_PENDING_SLOTS; ++index) {
        ll_pending_t *slot = &link->pending[index];
        if (!slot->used || (now_us < slot->next_us)) {
            continue;
        }
        if (slot->retries >= LL_MAX_RETRIES) {
            slot->used = false;
            ++link->stats.gave_up;
            if (link->cb.gave_up != NULL) {
                link->cb.gave_up(link->cb.ctx, slot->type, slot->req_id);
            }
            continue;
        }
        ++slot->retries;
        ++link->stats.retries;
        raw_write(link, slot->bytes, slot->length);
        slot->next_us = now_us + LL_RETRY_US;
    }
    if (link->up && ((now_us - link->last_rx_us) > LL_LINK_DOWN_US)) {
        link->up = false;
        ++link->stats.link_downs;
    }
}

static bool seen_before(ll_link_t *link, const ll_frame_t *frame)
{
    ll_seen_t *oldest = &link->seen[0];

    for (size_t index = 0U; index < LL_DUP_SLOTS; ++index) {
        ll_seen_t *entry = &link->seen[index];
        bool fresh = entry->used
            && ((link->now_us - entry->at_us) < LL_DUP_WINDOW_US);
        if (fresh && (entry->seq == frame->seq)
            && (entry->type == frame->type)) {
            return true;
        }
        if (!fresh) {
            entry->used = false;
        }
        if (!entry->used) {
            oldest = entry;
        } else if (oldest->used && (entry->at_us < oldest->at_us)) {
            oldest = entry;
        }
    }
    oldest->used = true;
    oldest->seq = frame->seq;
    oldest->type = frame->type;
    oldest->at_us = link->now_us;
    return false;
}

static void handle_ack(ll_link_t *link, const ll_frame_t *frame)
{
    if (frame->len < 2U) {
        return;
    }
    for (size_t index = 0U; index < LL_PENDING_SLOTS; ++index) {
        ll_pending_t *slot = &link->pending[index];
        if (slot->used && (slot->seq == frame->payload[0])
            && (slot->type == frame->payload[1])) {
            uint64_t rtt = link->now_us - slot->first_us;
            uint32_t rtt_us = (rtt > 0xFFFFFFFFU) ? 0xFFFFFFFFU
                                                  : (uint32_t)rtt;
            slot->used = false;
            link->stats.last_rtt_us = rtt_us;
            if (rtt_us > link->stats.max_rtt_us) {
                link->stats.max_rtt_us = rtt_us;
            }
            if (link->cb.acked != NULL) {
                link->cb.acked(link->cb.ctx, slot->type, slot->req_id,
                               rtt_us);
            }
            return;
        }
    }
}

static void on_frame(void *ctx, const ll_frame_t *frame)
{
    ll_link_t *link = ctx;

    ++link->stats.rx_frames;
    link->last_rx_us = link->now_us;
    link->rx_seen = true;
    link->up = true;
    if (frame->type == LL_ACK) {
        handle_ack(link, frame);
        return;
    }
    if (frame->type == LL_HELLO) {
        /* The peer restarted: its sequence numbers start again. */
        ++link->stats.hellos_rx;
        memset(link->seen, 0, sizeof(link->seen));
    } else if (frame->type == LL_HEARTBEAT) {
        ++link->stats.heartbeats_rx;
    }
    if (ll_type_needs_ack(frame->type)) {
        const uint8_t ack[2] = {frame->seq, frame->type};
        (void)send_frame(link, LL_ACK, frame->req_id, ack, sizeof(ack));
        if (seen_before(link, frame)) {
            ++link->stats.duplicates;
            return;
        }
    }
    if (link->cb.deliver != NULL) {
        link->cb.deliver(link->cb.ctx, frame);
    }
}

void ll_link_rx(ll_link_t *link, const uint8_t *data, size_t length,
                uint64_t now_us)
{
    link->now_us = now_us;
    for (size_t index = 0U; index < length; ++index) {
        (void)ll_decode_byte(&link->dec, data[index], on_frame, link);
    }
}

bool ll_link_is_up(const ll_link_t *link)
{
    return link->up;
}
