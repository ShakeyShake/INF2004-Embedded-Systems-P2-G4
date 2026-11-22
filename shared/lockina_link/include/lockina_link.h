#ifndef LOCKINA_LINK_H
#define LOCKINA_LINK_H

/* Pico <-> XIAO frame protocol (Week 6 design review, Section 4.1).
 *
 *   A5 | len | type | seq | req_id | payload (len bytes) | crc_lo | crc_hi
 *
 * len is 0..16. The CRC is CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)
 * over len..payload (the start byte is not included), sent little-endian.
 * A full frame is at most 23 bytes.
 *
 * Pure C99, integer only, no hardware or OS dependencies. Built by the
 * Pico (CMake), the XIAO (ESP-IDF component) and the host unit tests.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LL_START_BYTE        0xA5U
#define LL_MAX_PAYLOAD       16U
#define LL_OVERHEAD          7U
#define LL_MAX_FRAME         (LL_MAX_PAYLOAD + LL_OVERHEAD)
#define LL_PROTOCOL_VERSION  1U

/* Timing from Section 4.1. */
#define LL_HEARTBEAT_US      1000000U
#define LL_LINK_DOWN_US      5000000U
#define LL_RETRY_US          200000U
#define LL_MAX_RETRIES       3U
/* Retries end 800 ms after the first send, so 2 s covers every repeat. */
#define LL_DUP_WINDOW_US     2000000U
#define LL_PENDING_SLOTS     4U
#define LL_DUP_SLOTS         8U

typedef enum {
    /* Both directions */
    LL_HELLO          = 0x01, /* payload: version, role (ll_role_t) */
    LL_HEARTBEAT      = 0x02, /* payload: uptime_s (u32 LE) */
    LL_ACK            = 0x03, /* payload: acked seq, acked type */
    /* Pico -> XIAO (Week 6) */
    LL_MODE_REQ       = 0x10, /* reserved, not implemented yet */
    LL_EXPR_REQ       = 0x11, /* reserved */
    LL_MOTION         = 0x12, /* payload: 1 = start, 0 = stop */
    LL_NOTIFY_ABSENCE = 0x13, /* 16-byte progress snapshot, lockina_progress.h */
    LL_NOTIFY_SUMMARY = 0x14, /* same snapshot at session end (FR26), text only */
    /* XIAO -> Pico (Week 6) */
    LL_FACE           = 0x20, /* owner setup command: version, action */
    LL_IDENTITY       = 0x21, /* owner status: status, samples, enrolled, version */
    LL_EXPRESSION     = 0x22, /* XIAO -> Pico, no ACK: see below */
    LL_SKIPPED        = 0x23, /* reserved */
    LL_NOTIFY_STATUS  = 0x24, /* episode LE32, queued/sent/failed/uncertain */
    LL_PRESENCE       = 0x25, /* XIAO -> Pico, no ACK: see below */
    /* Test-bench types, not in the Week 6 list: review with Belle. */
    LL_CAPTURE_REQ    = 0x70, /* Pico -> XIAO, no payload, req_id set */
    LL_CAPTURE_DONE   = 0x71, /* XIAO -> Pico: status, jpeg_size (u32 LE) */
    LL_THUMB_DATA     = 0x72  /* XIAO -> Pico, no ACK: see below */
} ll_type_t;

/* Photo preview for the Pico screen. After CAPTURE_DONE the XIAO sends
 * the photo shrunk to LL_THUMB_W x LL_THUMB_H RGB565 pixels, row by row,
 * as THUMB_DATA frames with the capture's req_id:
 *   first_pixel (u16 LE) | up to LL_THUMB_PER_FRAME pixels (u16 LE each)
 * Not ACKed: a lost frame just leaves a gap. About 3 s at 115200 baud.
 */
#define LL_THUMB_W          120U
#define LL_THUMB_H          90U
#define LL_THUMB_PIXELS     (LL_THUMB_W * LL_THUMB_H)
#define LL_THUMB_PER_FRAME  7U

/* Person detection from the XIAO camera (vision_task). Sent after every
 * detection cycle (about 1 Hz) and at once when the state changes:
 *   present (0/1) | people (0..LL_PRESENCE_MAX_PEOPLE) |
 *   centre_x (0..100, % of frame width, LL_PRESENCE_NO_BOX if none) |
 *   height (0..100, % of frame height; bigger = closer)
 * present is debounced on the XIAO, so the Pico can act on it directly.
 * Not ACKed: the next cycle repeats it. No PRESENCE for
 * LL_PRESENCE_STALE_US means the camera stopped (skipped, busy or off).
 */
#define LL_PRESENCE_LEN         4U
#define LL_PRESENCE_MAX_PEOPLE  10U
#define LL_PRESENCE_NO_BOX      255U
#define LL_PRESENCE_STALE_US    5000000U

/* Expression from the XIAO camera (expression.c), once per vision cycle:
 *   face (0/1) | label (this cycle) | stable (after the steadiness vote) |
 *   d_happy (int8, happy minus neutral) | d_upset (int8)
 * labels: 0 happy, 1 neutral, 2 upset. neutral whenever there is no face.
 * Not ACKed: the next cycle repeats it. The Pico reacts to stable only.
 */
#define LL_EXPRESSION_LEN       5U
#define LL_EXPR_HAPPY           0U
#define LL_EXPR_NEUTRAL         1U
#define LL_EXPR_UPSET           2U

typedef enum {
    LL_ROLE_PICO = 0,
    LL_ROLE_XIAO = 1
} ll_role_t;

typedef enum {
    LL_CAPTURE_OK          = 0,
    LL_CAPTURE_CAMERA_FAIL = 1,
    LL_CAPTURE_NO_MEMORY   = 2,
    LL_CAPTURE_BUSY        = 3
} ll_capture_status_t;

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint8_t req_id;
    uint8_t len;
    uint8_t payload[LL_MAX_PAYLOAD];
} ll_frame_t;

/* ---- Layer 1: CRC, encode, byte-stream decoder ---------------------- */

uint16_t ll_crc16(const uint8_t *data, size_t length);

/* Returns the encoded length (7..23), or 0 if frame->len is too long. */
size_t ll_encode(const ll_frame_t *frame, uint8_t out[LL_MAX_FRAME]);

typedef struct {
    uint8_t buf[LL_MAX_FRAME];
    size_t used;
    uint32_t bad_len;       /* length byte > 16 */
    uint32_t bad_crc;
    uint32_t skipped_bytes; /* bytes dropped while looking for 0xA5 */
} ll_decoder_t;

typedef void (*ll_frame_cb_t)(void *ctx, const ll_frame_t *frame);

/* Zero-initialise the decoder before use. Feeds one byte; calls on_frame
 * for every valid frame. On a bad length or CRC the decoder rescans from
 * the byte after the rejected start byte. Returns frames delivered.
 */
unsigned int ll_decode_byte(ll_decoder_t *dec, uint8_t byte,
                            ll_frame_cb_t on_frame, void *ctx);

/* ---- Layer 2: link with heartbeat, ACK, retry and duplicates -------- */

typedef struct {
    /* Must not block: queue the bytes and return. */
    void (*write)(void *ctx, const uint8_t *data, size_t length);
    /* Every new, non-duplicate frame except ACK. */
    void (*deliver)(void *ctx, const ll_frame_t *frame);
    /* A reliable frame was ACKed; rtt_us is from its first send. */
    void (*acked)(void *ctx, uint8_t type, uint8_t req_id, uint32_t rtt_us);
    /* A reliable frame was not ACKed after LL_MAX_RETRIES retries. */
    void (*gave_up)(void *ctx, uint8_t type, uint8_t req_id);
    void *ctx;
} ll_callbacks_t;

typedef struct {
    bool used;
    uint8_t type;
    uint8_t seq;
    uint8_t req_id;
    uint8_t retries;
    uint8_t length;
    uint8_t bytes[LL_MAX_FRAME];
    uint64_t first_us;
    uint64_t next_us;
} ll_pending_t;

typedef struct {
    bool used;
    uint8_t seq;
    uint8_t type;
    uint64_t at_us;
} ll_seen_t;

typedef struct {
    uint32_t tx_frames;
    uint32_t rx_frames;
    uint32_t retries;
    uint32_t gave_up;
    uint32_t duplicates;
    uint32_t heartbeats_rx;
    uint32_t hellos_rx;
    uint32_t pending_full;
    uint32_t link_downs;
    uint32_t last_rtt_us;
    uint32_t max_rtt_us;
} ll_stats_t;

typedef struct {
    ll_callbacks_t cb;
    ll_decoder_t dec;
    ll_role_t role;
    uint8_t tx_seq;
    bool up;
    bool rx_seen;
    bool hello_sent;
    uint64_t now_us;
    uint64_t last_rx_us;
    uint64_t next_heartbeat_us;
    ll_pending_t pending[LL_PENDING_SLOTS];
    ll_seen_t seen[LL_DUP_SLOTS];
    ll_stats_t stats;
} ll_link_t;

void ll_link_init(ll_link_t *link, ll_role_t role, const ll_callbacks_t *cb);

/* Sends HELLO on the first call, then heartbeats, retries and link-down
 * detection. Call often (every few ms); never blocks.
 */
void ll_link_poll(ll_link_t *link, uint64_t now_us);

/* Feed received bytes. now_us is the receive time. */
void ll_link_rx(ll_link_t *link, const uint8_t *data, size_t length,
                uint64_t now_us);

/* Sends a frame. Types that need an ACK are retried automatically.
 * Returns false if the payload is too long or every retry slot is busy.
 */
bool ll_link_send(ll_link_t *link, uint8_t type, uint8_t req_id,
                  const uint8_t *payload, uint8_t length);

bool ll_link_is_up(const ll_link_t *link);
bool ll_type_needs_ack(uint8_t type);
const char *ll_type_name(uint8_t type);

/* Little-endian helpers for payloads. */
void ll_put_u32(uint8_t *out, uint32_t value);
uint32_t ll_get_u32(const uint8_t *in);

#endif
