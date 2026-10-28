#ifndef DEBOUNCE_H
#define DEBOUNCE_H

/* Input debounce statechart (Week 6 Section 6.2), one per input.
 *
 *   RELEASED --press level--> PRESS_DEBOUNCE --timer, pressed--> PRESSED
 *   PRESS_DEBOUNCE --timer, released--> RELEASED
 *   PRESSED --release level--> RELEASE_DEBOUNCE --timer, released--> RELEASED
 *   RELEASE_DEBOUNCE --timer, pressed--> PRESSED
 *   any edge while debouncing restarts the timer
 *
 * Pure logic: the caller passes the pin level already converted to
 * "pressed" (so active-low buttons and the active-high touch share it).
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DB_RELEASED = 0,
    DB_PRESS_DEBOUNCE,
    DB_PRESSED,
    DB_RELEASE_DEBOUNCE
} debounce_state_t;

typedef enum {
    DB_EVENT_NONE = 0,
    DB_EVENT_PRESS,
    DB_EVENT_RELEASE
} debounce_event_t;

typedef struct {
    debounce_state_t state;
    uint32_t window_us;
    uint64_t timer_start_us;
    uint64_t press_start_us;  /* first edge of the press being debounced */
    uint32_t bounces;         /* edges that restarted the timer */
    uint32_t presses;
    uint32_t releases;
} debounce_t;

void debounce_init(debounce_t *db, uint32_t window_us);

/* edges: number of edges seen since the last call (from the GPIO ISR).
 * edge_us: time of the first of those edges, or 0 if none.
 */
debounce_event_t debounce_update(debounce_t *db, bool pressed,
                                 uint32_t edges, uint64_t edge_us,
                                 uint64_t now_us);

#endif
