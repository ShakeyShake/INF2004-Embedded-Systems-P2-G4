#include <string.h>
#include "debounce.h"

void debounce_init(debounce_t *db, uint32_t window_us)
{
    memset(db, 0, sizeof(*db));
    db->state = DB_RELEASED;
    db->window_us = window_us;
}

debounce_event_t debounce_update(debounce_t *db, bool pressed,
                                 uint32_t edges, uint64_t edge_us,
                                 uint64_t now_us)
{
    bool expired = (now_us - db->timer_start_us) >= db->window_us;

    switch (db->state) {
    case DB_RELEASED:
        /* A press edge, or a level seen before its IRQ was handled. */
        if ((edges > 0U) || pressed) {
            db->state = DB_PRESS_DEBOUNCE;
            db->timer_start_us = now_us;
            db->press_start_us = (edges > 0U) ? edge_us : now_us;
        }
        break;
    case DB_PRESS_DEBOUNCE:
        if (edges > 0U) {
            db->timer_start_us = now_us;
            db->bounces += edges;
        } else if (expired) {
            if (pressed) {
                db->state = DB_PRESSED;
                ++db->presses;
                return DB_EVENT_PRESS;
            }
            db->state = DB_RELEASED;
        }
        break;
    case DB_PRESSED:
        if ((edges > 0U) || !pressed) {
            db->state = DB_RELEASE_DEBOUNCE;
            db->timer_start_us = now_us;
        }
        break;
    case DB_RELEASE_DEBOUNCE:
        if (edges > 0U) {
            db->timer_start_us = now_us;
            db->bounces += edges;
        } else if (expired) {
            if (!pressed) {
                db->state = DB_RELEASED;
                ++db->releases;
                return DB_EVENT_RELEASE;
            }
            db->state = DB_PRESSED;
        }
        break;
    default:
        db->state = DB_RELEASED;
        break;
    }
    return DB_EVENT_NONE;
}
