#ifndef REACTIONS_H
#define REACTIONS_H

/* buzzer + led + servo reactions (FR20). one call per event from control_task.
 * owns the buzzer while playing - don't mix with feedback_play() or the tones stomp each other
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    REACT_GREET = 0,
    REACT_LEVEL_UP,
    REACT_CUE,
    REACT_AWAY,
    REACT_RETURN_PROMPT,
    REACT_RESUME,
    REACT_SESSION_END,
    REACT_HAPPY,
    REACT_NEUTRAL,
    REACT_UPSET,
    REACT_ERROR,
    REACT_COUNT
} reaction_id_t;

/* after feedback_init and motion_init */
void reactions_init(void);

/* false if a higher-priority reaction is still playing */
bool reactions_play(reaction_id_t id);

/* led colour between reactions - the state colour (studying, paused, ...) */
void reactions_set_idle_colour(uint8_t r, uint8_t g, uint8_t b);

bool reactions_busy(void);
void reactions_poll(uint64_t now_us);

const char *reaction_name(reaction_id_t id);

#endif /* REACTIONS_H */
