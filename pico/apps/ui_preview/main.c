#include "pico/stdlib.h"
#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "health.h"
#include "touch.h"

#include "startup_image.h"
#include "session_images.h"
#include "extra_session_images.h"
#include "bonus_preview_images.h"

typedef enum {
    PREVIEW_STARTUP,
    PREVIEW_HELLO,
    PREVIEW_STUDYING,
    PREVIEW_PAUSED,
    PREVIEW_RESUME,
    PREVIEW_ENDED,
    PREVIEW_GETTING_READY,
    PREVIEW_CAMERA_PROMPT,
    PREVIEW_REGISTRATION_COMPLETE,
    PREVIEW_REGISTRATION_RETRY,
    PREVIEW_MILESTONE,
    PREVIEW_LEVEL_UP
} preview_screen_t;

static void draw_preview_number(uint16_t *pixels, uint16_t y0, uint16_t rows,
                                unsigned x, unsigned y, const char *number)
{
    static const uint8_t digits[10][7] = {
        {14, 17, 19, 21, 25, 17, 14}, // 0
        { 4, 12,  4,  4,  4,  4, 14}, // 1
        {14, 17,  1,  2,  4,  8, 31}, // 2
        {30,  1,  1, 14,  1,  1, 30}, // 3
        { 2,  6, 10, 18, 31,  2,  2}, // 4
        {31, 16, 16, 30,  1,  1, 30}, // 5
        {14, 16, 16, 30, 17, 17, 14}, // 6
        {31,  1,  2,  4,  8,  8,  8}, // 7
        {14, 17, 17, 14, 17, 17, 14}, // 8
        {14, 17, 17, 15,  1,  1, 14}  // 9
    };

    for (; *number != '\0'; ++number, x += 18U) {
        if (*number < '0' || *number > '9') {
            continue;
        }

        for (unsigned dy = 0; dy < 21U; ++dy) {
            unsigned screen_y = y + dy;
            if (screen_y < y0 || screen_y >= y0 + rows) {
                continue;
            }

            uint8_t bits = digits[*number - '0'][dy / 3U];
            for (unsigned dx = 0; dx < 15U && x + dx < 240U; ++dx) {
                if (bits & (1U << (4U - dx / 3U))) {
                    pixels[(screen_y - y0) * 240U + x + dx] = 0x3808U;
                }
            }
        }
    }
}

static void render_preview(uint16_t *pixels, uint16_t y0, uint16_t rows,
                           void *context)
{
    const preview_screen_t screen = *(const preview_screen_t *)context;

    static const uint16_t *const images[] = {
        [PREVIEW_STARTUP] = startup_image,
        [PREVIEW_HELLO] = hello_image,
        [PREVIEW_STUDYING] = studying_image,
        [PREVIEW_PAUSED] = paused_image,
        [PREVIEW_RESUME] = resume_image,
        [PREVIEW_ENDED] = ended_image,
        [PREVIEW_GETTING_READY] = getting_ready_image,
        [PREVIEW_CAMERA_PROMPT] = camera_prompt_image,
        [PREVIEW_REGISTRATION_COMPLETE] = registration_complete_image,
        [PREVIEW_REGISTRATION_RETRY] = registration_retry_image,
        [PREVIEW_MILESTONE] = milestone_image,
        [PREVIEW_LEVEL_UP] = level_up_image,
    };

    const uint16_t *image = images[screen];

    for (uint16_t row = 0; row < rows; ++row) {
        for (uint16_t x = 0; x < 240U; ++x) {
            pixels[row * 240U + x] = image[(y0 + row) * 240U + x];
        }
    }

    if (screen == PREVIEW_STUDYING) {
        draw_preview_number(pixels, y0, rows, 130U, 175U, "25");
        draw_preview_number(pixels, y0, rows, 157U, 202U, "2");
    }
}

int main(void)
{
    stdio_init_all();
    (void)health_boot();
    events_init();

    preview_screen_t screen = PREVIEW_STARTUP;

    touch_init();
    buttons_init();
    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render_preview, &screen);
    display_invalidate(DISPLAY_ALL_STRIPS);
    health_start_watchdog();

    for (;;) {
        uint64_t now_us = time_us_64();
        touch_poll(now_us);
        buttons_poll(now_us);

        event_t event;
        while (events_get(&event)) {
            preview_screen_t next = screen;

            if (screen >= PREVIEW_GETTING_READY) {
                if (event.type == EV_TOUCH_PRESS) {
                    next = (screen == PREVIEW_LEVEL_UP)
                        ? PREVIEW_GETTING_READY
                        : (preview_screen_t)(screen + 1);
                } else if (event.type == EV_BUTTON_A_HOLD) {
                    next = PREVIEW_HELLO;
                }
            } else if (event.type == EV_TOUCH_PRESS) {
                if (screen == PREVIEW_STARTUP || screen == PREVIEW_ENDED) {
                    next = PREVIEW_HELLO;
                } else if (screen == PREVIEW_HELLO || screen == PREVIEW_RESUME) {
                    next = PREVIEW_STUDYING;
                } else if (screen == PREVIEW_STUDYING) {
                    next = PREVIEW_PAUSED;
                } else if (screen == PREVIEW_PAUSED) {
                    next = PREVIEW_RESUME;
                }
            } else if (event.type == EV_BUTTON_A_HOLD) {
                if (screen == PREVIEW_HELLO) {
                    next = PREVIEW_GETTING_READY;
                } else if (screen == PREVIEW_STUDYING ||
                           screen == PREVIEW_PAUSED ||
                           screen == PREVIEW_RESUME) {
                    next = PREVIEW_ENDED;
                }
            }

            if (next != screen) {
                screen = next;
                display_invalidate(DISPLAY_ALL_STRIPS);
            }
        }

        display_poll(now_us);
        health_poll(now_us);
    }
}