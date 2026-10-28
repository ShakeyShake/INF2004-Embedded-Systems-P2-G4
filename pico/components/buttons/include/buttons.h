#ifndef BUTTONS_H
#define BUTTONS_H

/* Onboard buttons A (GP20) and B (GP21): active low with pull-ups,
 * debounced per Section 6.2. Posts EV_BUTTON_PRESS / EV_BUTTON_RELEASE
 * with arg = BUTTON_A or BUTTON_B.
 */

#include <stdbool.h>
#include <stdint.h>
#include "debounce.h"
#include "event_queue.h"

void buttons_init(void);
void buttons_poll(uint64_t now_us);
bool buttons_level(button_id_t button);
const debounce_t *buttons_debounce(button_id_t button);

#endif
