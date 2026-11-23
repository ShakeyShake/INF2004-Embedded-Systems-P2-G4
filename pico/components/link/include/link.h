#ifndef LINK_H
#define LINK_H

/* Pico side of the XIAO link (link_task in Week 6 Section 3).
 * UART0 RX ISR copies bytes into a 512-byte ring; link_poll feeds them
 * to shared/lockina_link and drains a TX ring into the UART FIFO, so
 * nothing here ever waits for the XIAO.
 *
 * Posts EV_LINK_UP / EV_LINK_DOWN / EV_LINK_HELLO, EV_CAPTURE_DONE,
 * EV_CAPTURE_FAILED, EV_MOTION_ACKED and EV_PRESENCE (on change).
 * Photo preview rows
 * (THUMB_DATA) are too many for the event inbox, so they go straight to
 * a handler the app sets.
 */

#include <stdbool.h>
#include <stdint.h>
#include "lockina_link.h"
#include "lockina_progress.h"

typedef struct {
    uint32_t rx_bytes;
    uint32_t rx_overflow;     /* RX ring full in the ISR */
    uint32_t tx_overflow;     /* TX ring full: frame dropped */
    uint32_t bad_crc;
    uint32_t bad_len;
    uint32_t skipped_bytes;   /* boot text and noise */
    ll_stats_t ll;
} link_stats_t;

/* Called from link_poll for each THUMB_DATA frame: count pixels for
 * positions first_pixel.. of the LL_THUMB_W x LL_THUMB_H preview.
 */
typedef void (*link_thumb_fn)(uint8_t req_id, uint16_t first_pixel,
                              const uint16_t *pixels, uint8_t count);

/* Latest person detection from the XIAO camera (PRESENCE, about 1 Hz).
 * valid is false before the first report or when none came for
 * LL_PRESENCE_STALE_US (camera off, busy or skipping while the head
 * moves); the other fields then keep the last values.
 */
typedef struct {
    bool valid;
    bool present;       /* debounced on the XIAO */
    uint8_t people;
    uint8_t centre_x;   /* % of frame width, LL_PRESENCE_NO_BOX if none */
    uint8_t height;     /* % of frame height, bigger = closer */
    uint64_t at_us;     /* when the last report arrived */
} link_presence_t;

void link_init(void);
void link_set_thumb_handler(link_thumb_fn handler);
void link_poll(uint64_t now_us);
bool link_up(void);
bool link_send_motion(bool start);
/* Sends CAPTURE_REQ with a fresh request ID. Returns 0 if it could not
 * be queued, else the request ID (1..255).
 */
uint8_t link_request_capture(void);
bool link_request_notify_absence(uint32_t episode_id);
bool link_request_notify_progress(const ll_progress_t *progress);
/* FR26: end-of-session summary, same snapshot and NOTIFY_STATUS replies. */
bool link_request_notify_summary(const ll_progress_t *progress);
bool link_face_command(uint8_t command);
typedef struct { uint8_t status, samples; bool enrolled; uint64_t at_us; } link_identity_t;
link_identity_t link_identity(void);
link_presence_t link_presence(uint64_t now_us);
link_stats_t link_stats(void);
void link_reset_stats(void);

#endif
