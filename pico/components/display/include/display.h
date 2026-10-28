#ifndef DISPLAY_H
#define DISPLAY_H

/* ST7789 240x240 on SPI0 (mode 3, no CS), based on Jia Shin's
 * image_cycle_test.c. Drawing is split into 240x20 strips: each poll
 * sends at most one strip, by DMA, so the main loop never waits for the
 * screen. The app supplies a renderer that fills one strip on request.
 */

#include <stdbool.h>
#include <stdint.h>
#include "lockina_config.h"

#define DISPLAY_STRIPS (DISPLAY_HEIGHT / DISPLAY_STRIP_ROWS)
#define DISPLAY_ALL_STRIPS ((1U << DISPLAY_STRIPS) - 1U)

/* Fill DISPLAY_WIDTH x rows pixels (RGB565) for screen rows y0.. */
typedef void (*display_render_fn)(uint16_t *pixels, uint16_t y0,
                                  uint16_t rows, void *ctx);
/* Called from display_poll once a strip has fully left the SPI port. */
typedef void (*display_sent_fn)(uint16_t strip, uint64_t now_us, void *ctx);

typedef struct {
    uint32_t spi_hz;          /* actual SPI clock */
    uint32_t frames;          /* full-screen redraws completed */
    uint32_t strips;
    uint32_t last_frame_us;   /* first strip start to last strip sent */
    uint32_t max_frame_us;
    uint32_t last_strip_us;   /* render + DMA for one strip */
    uint32_t max_strip_us;
    uint32_t max_render_us;
    uint32_t max_poll_us;     /* time spent inside display_poll */
} display_stats_t;

/* Blocking reset and init sequence (about 0.4 s, boot only). */
void display_init(uint32_t spi_hz);
/* Changes the SPI clock between strips. Returns the actual clock. */
uint32_t display_set_spi_hz(uint32_t spi_hz);
void display_set_renderer(display_render_fn render, void *ctx);
void display_set_sent_hook(display_sent_fn sent, void *ctx);
/* Marks strips for redraw (bit n = rows 20n..20n+19). */
void display_invalidate(uint32_t strip_mask);
void display_invalidate_rows(uint16_t y0, uint16_t rows);
/* Like display_invalidate, but these strips are sent before any others
 * (touch feedback must not wait behind a full-screen redraw, NFR1).
 */
void display_invalidate_urgent(uint32_t strip_mask);
void display_poll(uint64_t now_us);
/* True while strips are waiting or a DMA transfer is running. */
bool display_busy(void);
display_stats_t display_stats(void);
void display_reset_stats(void);

#endif
