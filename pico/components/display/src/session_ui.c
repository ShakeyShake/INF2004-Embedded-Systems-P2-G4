#include <inttypes.h>
#include <stdio.h>

#include "gfx.h"
#include "session_ui.h"

void session_ui_render(uint16_t *pixels, uint16_t y0, uint16_t rows,
                       void *context)
{
    const session_ui_view_t *view = context;
    gfx_strip_t strip = {pixels, y0, rows};

    gfx_fill(&strip, GFX_BLACK);
    if (view == NULL) {
        return;
    }

    gfx_text(&strip, 16, 16, "LOCKINA", GFX_WHITE, 3);
    gfx_rect(&strip, 16, 50, 208, 2, GFX_CYAN);

    if (view->state == SESSION_UI_WAITING_FOR_TAP) {
        gfx_text(&strip, 16, 76, "Tap to resume", GFX_YELLOW, 2);
        gfx_text(&strip, 16, 108, "Touch the sensor", GFX_WHITE, 2);
    } else {
        gfx_text(&strip, 16, 76, "Studying", GFX_GREEN, 2);
    }

    uint16_t face_colour = (view->state == SESSION_UI_STUDYING)
    ? GFX_GREEN : GFX_YELLOW;

    gfx_rect(&strip, 100, 140, 40, 32, face_colour);
    gfx_rect(&strip, 109, 148, 5, 5, GFX_BLACK);
    gfx_rect(&strip, 126, 148, 5, 5, GFX_BLACK);
    gfx_rect(&strip, 112, 161, 16, 3, GFX_BLACK);

    if (view->state == SESSION_UI_STUDYING) {
        gfx_rect(&strip, 109, 157, 3, 4, GFX_BLACK);
        gfx_rect(&strip, 128, 157, 3, 4, GFX_BLACK);
    }


    char xp_text[16];
    snprintf(xp_text, sizeof(xp_text), "XP: %" PRIu32, view->xp);
    gfx_text(&strip, 16, 184, xp_text, GFX_WHITE, 2);
}