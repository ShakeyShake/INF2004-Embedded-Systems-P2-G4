#ifndef EVENT_QUEUE_H
#define EVENT_QUEUE_H

/* The control inbox (mirrors CTRL_MBF: 16 slots x 24 bytes).
 * Producers never block: a full queue drops the event and counts it.
 * Only the control logic that reads this queue changes system state.
 * Post from task (main loop) context only, never from an ISR: ISRs set
 * flags or buffer bytes, and the owning module posts on its next poll.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    EV_NONE = 0,
    EV_TOUCH_PRESS,      /* t_us = edge time, v1 = debounce bounces */
    EV_TOUCH_RELEASE,
    EV_BUTTON_PRESS,     /* arg = BUTTON_A / BUTTON_B */
    EV_BUTTON_RELEASE,
    EV_GESTURE,          /* arg = GR10 gesture bit mask */
    EV_RADAR_FAULT,      /* no valid frame for RADAR_FAULT_MS */
    EV_RADAR_OK,         /* frames resumed */
    EV_LINK_UP,
    EV_LINK_DOWN,
    EV_LINK_HELLO,       /* arg = peer role */
    EV_CAPTURE_DONE,     /* arg = req_id, v1 = status, v2 = JPEG bytes */
    EV_CAPTURE_FAILED,   /* arg = req_id: no ACK after the retries */
    EV_MOTION_ACKED,     /* v1 = round-trip time in us */
    EV_SERVO_SETTLED,    /* arg = servo channel */
    EV_BUTTON_A_HOLD,    /* Button A held for 3 seconds */
    EV_PRESENCE,         /* XIAO camera: arg = 1 person in the room, 0 empty,
                            v1 = people. Posted only when arg changes */
    EV_NOTIFY_STATUS,    /* XIAO Telegram alert: arg = 0 queued, 1 sent,
                            2 failed; v1 = absence episode */
    EV_EXPRESSION,       /* XIAO camera: arg = steady label (LL_EXPR_*),
                            v1 = face seen, v2 = that label's lead over
                            neutral. Posted only when the label changes */
    EV_COUNT
} event_type_t;

typedef enum {
    BUTTON_A = 0,
    BUTTON_B = 1
} button_id_t;

typedef struct {
    uint8_t type;
    uint8_t source;
    uint16_t arg;
    int32_t v1;
    int32_t v2;
    uint64_t t_us;
} event_t;

typedef struct {
    uint32_t posted;
    uint32_t dropped;
    uint32_t high_water;
} event_stats_t;

void events_init(void);
/* Returns false (and counts a drop) when the inbox is full. */
bool events_post(const event_t *event);
bool events_post_simple(uint8_t type, uint16_t arg, int32_t v1, int32_t v2,
                        uint64_t t_us);
bool events_get(event_t *event);
uint32_t events_pending(void);
event_stats_t events_stats(void);
const char *event_name(uint8_t type);

#endif
