#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lockina_link.h"

/* ---- Layer 1 --------------------------------------------------------- */

static ll_frame_t got[8];
static unsigned int got_count;

static void collect(void *ctx, const ll_frame_t *frame)
{
    (void)ctx;
    if (got_count < 8U) {
        got[got_count] = *frame;
    }
    ++got_count;
}

static unsigned int feed(ll_decoder_t *dec, const uint8_t *data, size_t n)
{
    unsigned int frames = 0U;
    for (size_t index = 0U; index < n; ++index) {
        frames += ll_decode_byte(dec, data[index], collect, NULL);
    }
    return frames;
}

static size_t make_n(uint8_t type, uint8_t seq, uint8_t req,
                     const char *data, uint8_t length,
                     uint8_t out[LL_MAX_FRAME])
{
    ll_frame_t frame = {0};
    frame.type = type;
    frame.seq = seq;
    frame.req_id = req;
    frame.len = length;
    memcpy(frame.payload, data, frame.len);
    return ll_encode(&frame, out);
}

static size_t make(uint8_t type, uint8_t seq, uint8_t req, const char *text,
                   uint8_t out[LL_MAX_FRAME])
{
    return make_n(type, seq, req, text, (uint8_t)strlen(text), out);
}

static void test_crc(void)
{
    /* Standard check value for CRC-16/CCITT-FALSE. */
    assert(ll_crc16((const uint8_t *)"123456789", 9U) == 0x29B1U);
    assert(ll_crc16(NULL, 0U) == 0xFFFFU);
}

static void test_encode_decode(void)
{
    uint8_t bytes[LL_MAX_FRAME];
    ll_decoder_t dec = {0};

    size_t n = make(LL_MOTION, 7U, 3U, "\x01", bytes);
    assert(n == 8U);
    assert(bytes[0] == 0xA5U && bytes[1] == 1U && bytes[2] == LL_MOTION);
    assert(bytes[3] == 7U && bytes[4] == 3U && bytes[5] == 1U);
    uint16_t crc = ll_crc16(&bytes[1], 5U);
    assert(bytes[6] == (crc & 0xFFU) && bytes[7] == (crc >> 8));

    got_count = 0U;
    assert(feed(&dec, bytes, n) == 1U);
    assert(got[0].type == LL_MOTION && got[0].seq == 7U);
    assert(got[0].req_id == 3U && got[0].len == 1U);
    assert(got[0].payload[0] == 1U);

    /* Largest frame is 23 bytes; 17 bytes of payload is refused. */
    n = make(LL_HEARTBEAT, 0U, 0U, "0123456789abcdef", bytes);
    assert(n == LL_MAX_FRAME);
    got_count = 0U;
    assert(feed(&dec, bytes, n) == 1U && got[0].len == 16U);
    ll_frame_t big = {0};
    big.len = 17U;
    assert(ll_encode(&big, bytes) == 0U);

    /* Empty payload, and one byte at a time across two frames. */
    uint8_t two[2 * LL_MAX_FRAME];
    size_t a = make(LL_HELLO, 1U, 0U, "", two);
    size_t b = make(LL_ACK, 2U, 0U, "\x07\x12", two + a);
    got_count = 0U;
    assert(feed(&dec, two, a + b) == 2U);
    assert(got[0].type == LL_HELLO && got[0].len == 0U);
    assert(got[1].type == LL_ACK && got[1].payload[1] == LL_MOTION);
    assert(dec.bad_crc == 0U && dec.bad_len == 0U);
}

static void test_rescan(void)
{
    uint8_t frame[LL_MAX_FRAME];
    size_t n = make_n(LL_CAPTURE_DONE, 9U, 4U, "\x00\x10\x27\x00\x00", 5U,
                      frame);
    ll_decoder_t dec = {0};

    /* XIAO ROM boot text, containing a stray 0xA5 and a bad length. */
    const uint8_t boot[] = "ESP-ROM:esp32s3\r\n\xA5\xFFrst:0x1\r\n";
    uint8_t stream[64];
    memcpy(stream, boot, sizeof(boot) - 1U);
    memcpy(stream + sizeof(boot) - 1U, frame, n);
    got_count = 0U;
    assert(feed(&dec, stream, sizeof(boot) - 1U + n) == 1U);
    assert(got[0].type == LL_CAPTURE_DONE && got[0].req_id == 4U);
    assert(ll_get_u32(&got[0].payload[1]) == 10000U);
    assert(dec.bad_len == 1U);
    assert(dec.skipped_bytes > 20U);

    /* A false start whose "frame" swallows the real one: the CRC fails
     * and the decoder must find the real frame inside the window.
     */
    ll_decoder_t dec2 = {0};
    uint8_t tricky[2 + LL_MAX_FRAME];
    tricky[0] = 0xA5U;
    tricky[1] = 0x03U; /* claims 3 bytes of payload: 10 bytes total */
    memcpy(&tricky[2], frame, n);
    got_count = 0U;
    assert(feed(&dec2, tricky, 2U + n) == 1U);
    assert(dec2.bad_crc == 1U);
    assert(got[0].type == LL_CAPTURE_DONE);

    /* A corrupted frame is counted and the next good one still decodes. */
    uint8_t broken[2 * LL_MAX_FRAME];
    memcpy(broken, frame, n);
    broken[6] ^= 0x40U;
    memcpy(broken + n, frame, n);
    ll_decoder_t dec3 = {0};
    got_count = 0U;
    assert(feed(&dec3, broken, 2U * n) == 1U);
    assert(dec3.bad_crc == 1U);
}

/* ---- Layer 2: two links connected through a lossy wire ---------------- */

typedef struct {
    ll_link_t link;
    uint8_t wire[512];
    size_t wire_len;
    bool drop_tx;
    ll_frame_t delivered[16];
    unsigned int delivered_count;
    unsigned int acked_count;
    unsigned int gave_up_count;
    uint8_t last_gave_up_req;
} side_t;

static void side_write(void *ctx, const uint8_t *data, size_t length)
{
    side_t *side = ctx;
    if (side->drop_tx) {
        return;
    }
    assert(side->wire_len + length <= sizeof(side->wire));
    memcpy(side->wire + side->wire_len, data, length);
    side->wire_len += length;
}

static void side_deliver(void *ctx, const ll_frame_t *frame)
{
    side_t *side = ctx;
    if (side->delivered_count < 16U) {
        side->delivered[side->delivered_count] = *frame;
    }
    ++side->delivered_count;
}

static void side_acked(void *ctx, uint8_t type, uint8_t req, uint32_t rtt)
{
    side_t *side = ctx;
    (void)type;
    (void)req;
    (void)rtt;
    ++side->acked_count;
}

static void side_gave_up(void *ctx, uint8_t type, uint8_t req)
{
    side_t *side = ctx;
    (void)type;
    side->last_gave_up_req = req;
    ++side->gave_up_count;
}

static void side_init(side_t *side, ll_role_t role)
{
    memset(side, 0, sizeof(*side));
    ll_callbacks_t cb = {side_write, side_deliver, side_acked, side_gave_up,
                         side};
    ll_link_init(&side->link, role, &cb);
}

/* Move bytes from one side's wire into the other side's receiver. */
static void carry(side_t *from, side_t *to, uint64_t now)
{
    size_t length = from->wire_len;
    uint8_t copy[512];
    memcpy(copy, from->wire, length);
    from->wire_len = 0U;
    ll_link_rx(&to->link, copy, length, now);
}

static unsigned int count_type(const side_t *side, uint8_t type)
{
    unsigned int count = 0U;
    for (unsigned int i = 0U; (i < side->delivered_count) && (i < 16U); ++i) {
        count += (side->delivered[i].type == type) ? 1U : 0U;
    }
    return count;
}

static void step(side_t *pico, side_t *xiao, uint64_t now)
{
    ll_link_poll(&pico->link, now);
    ll_link_poll(&xiao->link, now);
    carry(pico, xiao, now);
    carry(xiao, pico, now);
}

static void test_link(void)
{
    static side_t pico;
    static side_t xiao;
    side_init(&pico, LL_ROLE_PICO);
    side_init(&xiao, LL_ROLE_XIAO);
    uint64_t now = 1000U;

    /* HELLO both ways brings the link up. */
    step(&pico, &xiao, now);
    assert(ll_link_is_up(&pico.link) && ll_link_is_up(&xiao.link));
    assert(count_type(&xiao, LL_HELLO) == 1U);
    assert(xiao.delivered[0].payload[1] == LL_ROLE_PICO);

    /* Clean reliable send: one delivery, one ACK, no retries. */
    const uint8_t start = 1U;
    assert(ll_link_send(&pico.link, LL_MOTION, 0U, &start, 1U));
    step(&pico, &xiao, now += 1000U);
    step(&pico, &xiao, now += 1000U);
    assert(count_type(&xiao, LL_MOTION) == 1U);
    assert(pico.acked_count == 1U && pico.link.stats.retries == 0U);

    /* Lost ACK: the XIAO's ACK is dropped twice, so the Pico retries and
     * the XIAO sees duplicates. It must ACK them but deliver once.
     */
    assert(ll_link_send(&pico.link, LL_CAPTURE_REQ, 5U, NULL, 0U));
    xiao.drop_tx = true;
    step(&pico, &xiao, now += 1000U);
    step(&pico, &xiao, now += LL_RETRY_US);
    xiao.drop_tx = false;
    step(&pico, &xiao, now += LL_RETRY_US);
    step(&pico, &xiao, now += 1000U);
    assert(count_type(&xiao, LL_CAPTURE_REQ) == 1U);
    assert(xiao.link.stats.duplicates == 2U);
    assert(pico.link.stats.retries == 2U);
    assert(pico.acked_count == 2U && pico.gave_up_count == 0U);

    /* No ACK at all: 3 retries, then give up with the request ID. */
    xiao.drop_tx = true;
    assert(ll_link_send(&pico.link, LL_CAPTURE_REQ, 6U, NULL, 0U));
    for (unsigned int i = 0U; i < 5U; ++i) {
        step(&pico, &xiao, now += LL_RETRY_US);
    }
    assert(pico.gave_up_count == 1U && pico.last_gave_up_req == 6U);
    assert(pico.link.stats.retries == 5U);
    xiao.drop_tx = false;

    /* Same seq and type long after the duplicate window is new again
     * (sequence numbers wrap every 256 frames).
     */
    unsigned int before = count_type(&xiao, LL_MOTION);
    ll_frame_t old = {0};
    old.type = LL_MOTION;
    old.seq = 200U;
    old.len = 1U;
    uint8_t bytes[LL_MAX_FRAME];
    size_t n = ll_encode(&old, bytes);
    ll_link_rx(&xiao.link, bytes, n, now += 1000U);
    ll_link_rx(&xiao.link, bytes, n, now += 1000U);
    assert(count_type(&xiao, LL_MOTION) == before + 1U);
    ll_link_rx(&xiao.link, bytes, n, now += LL_DUP_WINDOW_US + 1U);
    assert(count_type(&xiao, LL_MOTION) == before + 2U);

    /* Heartbeats every second keep the link up; silence takes it down
     * after 5 s.
     */
    uint32_t heartbeats = xiao.link.stats.heartbeats_rx;
    for (unsigned int i = 0U; i < 10U; ++i) {
        step(&pico, &xiao, now += 500000U);
    }
    assert(xiao.link.stats.heartbeats_rx >= heartbeats + 4U);
    assert(ll_link_is_up(&xiao.link));
    pico.drop_tx = true;
    for (unsigned int i = 0U; i < 12U; ++i) {
        step(&pico, &xiao, now += 500000U);
    }
    assert(!ll_link_is_up(&xiao.link));
    assert(xiao.link.stats.link_downs == 1U);
    pico.drop_tx = false;
    step(&pico, &xiao, now += 1000000U);
    assert(ll_link_is_up(&xiao.link));

    /* Every pending slot busy: further reliable sends are refused. */
    xiao.drop_tx = true;
    for (unsigned int i = 0U; i < LL_PENDING_SLOTS; ++i) {
        assert(ll_link_send(&pico.link, LL_MOTION, 0U, &start, 1U));
    }
    assert(!ll_link_send(&pico.link, LL_MOTION, 0U, &start, 1U));
    assert(pico.link.stats.pending_full == 1U);
    assert(!ll_link_send(&pico.link, LL_ACK, 0U, NULL, 0U));
}

int main(void)
{
    test_crc();
    test_encode_decode();
    test_rescan();
    test_link();
    assert(ll_get_u32((const uint8_t *)"\x78\x56\x34\x12") == 0x12345678U);
    assert(strcmp(ll_type_name(LL_CAPTURE_DONE), "CAPTURE_DONE") == 0);
    /* Photo preview frames are best effort and must fit one frame. */
    assert(!ll_type_needs_ack(LL_THUMB_DATA));
    assert(2U + (2U * LL_THUMB_PER_FRAME) <= LL_MAX_PAYLOAD);
    /* Presence repeats every cycle, so it is best effort too. */
    assert(strcmp(ll_type_name(LL_PRESENCE), "PRESENCE") == 0);
    assert(!ll_type_needs_ack(LL_PRESENCE));
    assert(LL_PRESENCE_LEN <= LL_MAX_PAYLOAD);
    assert(strcmp(ll_type_name(LL_EXPRESSION), "EXPRESSION") == 0);
    assert(!ll_type_needs_ack(LL_EXPRESSION));
    assert(LL_EXPRESSION_LEN <= LL_MAX_PAYLOAD);
    puts("lockina_link tests passed.");
    return 0;
}
