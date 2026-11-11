#ifndef GFX_H
#define GFX_H

/* Drawing into one display strip (a horizontal band of the screen).
 * Coordinates are full-screen pixels; anything outside the strip is
 * clipped, so the same draw calls work for every strip. Integer only.
 */

#include <stdint.h>

typedef struct {
    uint16_t *pixels;   /* DISPLAY_WIDTH x rows, RGB565 */
    uint16_t y0;
    uint16_t rows;
} gfx_strip_t;

#define GFX_RGB(r, g, b) ((uint16_t)((((uint16_t)(r) & 0xF8U) << 8) \
                         | (((uint16_t)(g) & 0xFCU) << 3)           \
                         | ((uint16_t)(b) >> 3)))
#define GFX_BLACK  0x0000U
#define GFX_WHITE  0xFFFFU
#define GFX_RED    0xF800U
#define GFX_GREEN  0x07E0U
#define GFX_BLUE   0x001FU
#define GFX_YELLOW 0xFFE0U
#define GFX_CYAN   0x07FFU
#define GFX_GREY   0x7BEFU

#define GFX_CHAR_W 6   /* 5x7 glyph plus one column of spacing */
#define GFX_CHAR_H 8

void gfx_fill(const gfx_strip_t *strip, uint16_t colour);
void gfx_rect(const gfx_strip_t *strip, int x, int y, int w, int h,
              uint16_t colour);
/* Draws text with the 5x7 font, scaled by an integer factor. Pixels
 * outside the glyphs are left unchanged. Returns the end x.
 */
int gfx_text(const gfx_strip_t *strip, int x, int y, const char *text,
             uint16_t colour, int scale);

#endif
