#include <string.h>
#include "event_queue.h"
#include "lockina_config.h"

_Static_assert(sizeof(event_t) <= 24U, "CTRL_MBF slots are 24 bytes");

static event_t slots[EVENT_QUEUE_SLOTS];
static uint32_t head;
static uint32_t tail;
static event_stats_t stats;

void events_init(void)
{
    memset(slots, 0, sizeof(slots));
    head = 0U;
    tail = 0U;
    memset(&stats, 0, sizeof(stats));
}

uint32_t events_pending(void)
{
    return head - tail;
}

bool events_post(const event_t *event)
{
    if (events_pending() >= EVENT_QUEUE_SLOTS) {
        ++stats.dropped;
        return false;
    }
    slots[head % EVENT_QUEUE_SLOTS] = *event;
    ++head;
    ++stats.posted;
    if (events_pending() > stats.high_water) {
        stats.high_water = events_pending();
    }
    return true;
}

bool events_post_simple(uint8_t type, uint16_t arg, int32_t v1, int32_t v2,
                        uint64_t t_us)
{
    event_t event;
    event.type = type;
    event.source = 0U;
    event.arg = arg;
    event.v1 = v1;
    event.v2 = v2;
    event.t_us = t_us;
    return events_post(&event);
}

bool events_get(event_t *event)
{
    if (head == tail) {
        return false;
    }
    *event = slots[tail % EVENT_QUEUE_SLOTS];
    ++tail;
    return true;
}

event_stats_t events_stats(void)
{
    return stats;
}

const char *event_name(uint8_t type)
{
    static const char *const names[EV_COUNT] = {
        "NONE", "TOUCH_PRESS", "TOUCH_RELEASE", "BUTTON_PRESS",
        "BUTTON_RELEASE", "GESTURE", "RADAR_FAULT", "RADAR_OK", "LINK_UP",
        "LINK_DOWN", "LINK_HELLO", "CAPTURE_DONE", "CAPTURE_FAILED",
        "MOTION_ACKED", "SERVO_SETTLED", "BUTTON_A_HOLD", "PRESENCE",
        "NOTIFY_STATUS", "EXPRESSION"
    };
    return (type < (uint8_t)EV_COUNT) ? names[type] : "UNKNOWN";
}
