#ifndef SESSION_UI_H
#define SESSION_UI_H

#include <stdint.h>

typedef enum {
    SESSION_UI_WAITING_FOR_TAP,
    SESSION_UI_STUDYING
} session_ui_state_t;

typedef struct {
    session_ui_state_t state;
    uint32_t xp;
} session_ui_view_t;

void session_ui_render(uint16_t *pixels, uint16_t y0, uint16_t rows,
                       void *context);

#endif