#ifndef TOUCH_H
#define TOUCH_H

/* TTP223 touch on TOUCH_PIN, debounced per Section 6.2.
 * Posts EV_TOUCH_PRESS (t_us = first edge time, v1 = bounces) and
 * EV_TOUCH_RELEASE to the control inbox.
 */

#include <stdbool.h>
#include <stdint.h>
#include "debounce.h"

void touch_init(void);
/* Optional logic-analyser marker: the ISR drives this pin high on the
 * press edge. The caller drives it low. Pass -1 to disable.
 */
void touch_set_marker(int pin);
void touch_poll(uint64_t now_us);
bool touch_level(void);
const debounce_t *touch_debounce(void);
uint32_t touch_irq_edges(void);

#endif
