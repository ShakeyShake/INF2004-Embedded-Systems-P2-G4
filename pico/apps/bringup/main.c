/* LOCKINA bring-up: starts every module except the servos and prints
 * events plus one status line per second. Nothing moves. Use it to check
 * that the integrated firmware boots and every sensor is talking.
 */
#include <inttypes.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "feedback.h"
#include "gesture.h"
#include "gfx.h"
#include "health.h"
#include "link.h"
#include "lockina_config.h"
#include "radar.h"
#include "touch.h"

static uint32_t touches;

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    (void)ctx;
    gfx_strip_t strip = {pixels, y0, rows};
    char line[32];

    gfx_fill(&strip, GFX_BLACK);
    gfx_text(&strip, 12, 12, "LOCKINA", GFX_YELLOW, 3);
    gfx_text(&strip, 12, 50, "bring-up", GFX_WHITE, 2);
    snprintf(line, sizeof(line), "touches %" PRIu32, touches);
    gfx_text(&strip, 12, 100, line, GFX_CYAN, 2);
}

int main(void)
{
    stdio_init_all();
    reset_info_t reset = health_boot();
    events_init();
    sleep_ms(1500U); /* boot only: lets the USB console attach */

    printf("\nLOCKINA bring-up. Reset: %s, boots since power-on %" PRIu32
           ", watchdog resets %" PRIu32 "\n", health_reset_name(reset.reason),
           reset.boots, reset.watchdog_resets);
    health_print_unconfirmed();

    touch_init();
    buttons_init();
    radar_init();
    link_init();
    feedback_init();
    bool gesture_ok = gesture_init();
    printf("Gesture sensor: %s (product 0x%04X)\n",
           gesture_ok ? "found" : "NOT FOUND", gesture_stats().product_id);
    display_init(DISPLAY_SPI_HZ);
    printf("Display SPI clock: %" PRIu32 " Hz\n", display_stats().spi_hz);
    display_set_renderer(render, NULL);
    display_invalidate(DISPLAY_ALL_STRIPS);
    feedback_leds(0U, 0U, 255U);
    health_start_watchdog();

    uint64_t next_status = time_us_64() + 1000000U;
    for (;;) {
        uint64_t now = time_us_64();
        touch_poll(now);
        buttons_poll(now);
        radar_poll(now);
        link_poll(now);
        gesture_poll(now);
        display_poll(now);
        feedback_poll(now);
        health_poll(now);

        event_t event;
        while (events_get(&event)) {
            printf("EVENT %s arg=%u v1=%" PRId32 " v2=%" PRId32 "\n",
                   event_name(event.type), event.arg, event.v1, event.v2);
            if (event.type == EV_TOUCH_PRESS) {
                ++touches;
                display_invalidate_rows(100U, 16U);
                feedback_play(TONE_BEEP);
            }
        }
        if (now >= next_status) {
            next_status += 1000000U;
            radar_stats_t r = radar_stats();
            link_stats_t l = link_stats();
            health_stats_t h = health_stats();
            printf("STATUS radar fps=%" PRIu32 " frames=%" PRIu32
                   " bad=%" PRIu32 " ovf=%" PRIu32 " | link %s rx=%" PRIu32
                   " crc=%" PRIu32 " hb=%" PRIu32 " | loop_max=%" PRIu32
                   "us late=%s\n", r.fps, r.frames, r.bad_frames,
                   r.overflow_bytes, link_up() ? "UP" : "down", l.rx_bytes,
                   l.bad_crc, l.ll.heartbeats_rx, h.loop_max_us,
                   (h.last_late != NULL) ? h.last_late : "-");
            health_reset_loop_max();
        }
    }
}
