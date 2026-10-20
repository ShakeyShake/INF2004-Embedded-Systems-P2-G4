#include <inttypes.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/uart.h"
#include "ld2450.h"

#define RADAR_TX_PIN 4U
#define RADAR_RX_PIN 5U
#define RADAR_BAUD 256000U

static void print_help(void)
{
    puts("\nLOCKINA mmWave test: candidate HLK-LD2450");
    puts("Sensor RX -> GP4; sensor TX -> GP5; GND -> GND; 5V -> VBUS.");
    puts("UART1: 256000 baud, 8N1. USB console: 115200.");
    puts("Receive-only test: no commands or settings are sent to the radar.");
    puts("h=help. Aim the antenna face into the room and walk across it.");
    puts("Positions in mm; speed in cm/s. Target slots are not person IDs.");
}

int main(void)
{
    stdio_init_all();
    uint actual_baud = uart_init(uart1, RADAR_BAUD);
    uart_set_hw_flow(uart1, false, false);
    uart_set_format(uart1, 8U, 1U, UART_PARITY_NONE);
    uart_set_fifo_enabled(uart1, true);
    /* GP4 stays an input: this test only receives on GP5. */
    gpio_init(RADAR_TX_PIN);
    gpio_set_dir(RADAR_TX_PIN, GPIO_IN);
    gpio_set_function(RADAR_RX_PIN, GPIO_FUNC_UART);

    ld2450_parser_t parser = {0};
    ld2450_report_t latest = {0};
    uint32_t bytes = 0U;
    uint32_t frames = 0U;
    uint32_t shown_frames = 0U;
    uint32_t last_frame_ms = 0U;
    bool was_connected = false;
    absolute_time_t next_status = make_timeout_time_ms(5000U);
    absolute_time_t next_output = get_absolute_time();

    for (;;) {
        /* Bound each batch so a noisy input cannot starve the console. */
        for (size_t batch = 0U; (batch < 256U) && uart_is_readable(uart1);
             ++batch) {
            uint8_t byte = (uint8_t)uart_getc(uart1);
            ++bytes;
            if (ld2450_feed(&parser, byte, &latest)) {
                ++frames;
                last_frame_ms = to_ms_since_boot(get_absolute_time());
            }
        }
        bool connected = stdio_usb_connected();
        if ((connected && !was_connected)
            || (getchar_timeout_us(0U) == 'h')) {
            print_help();
            printf("Actual UART baud: %u\n", actual_baud);
        }
        was_connected = connected;

        uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        bool online = (frames != 0U) && ((now_ms - last_frame_ms) < 2000U);
        if (time_reached(next_output)) {
            if (connected && online && (frames != shown_frames)) {
                unsigned int count = 0U;
                for (size_t index = 0U; index < LD2450_TARGET_COUNT; ++index) {
                    count += latest.targets[index].present ? 1U : 0U;
                }
                printf("[%" PRIu32 " ms] report=%" PRIu32 " targets=%u\n",
                       now_ms, frames, count);
                for (size_t index = 0U; index < LD2450_TARGET_COUNT; ++index) {
                    const ld2450_target_t *target = &latest.targets[index];
                    if (target->present) {
                        printf("  T%u x=%d mm y=%d mm speed=%d cm/s "
                               "resolution=%u mm\n", (unsigned int)index + 1U,
                               (int)target->x_mm, (int)target->y_mm,
                               (int)target->speed_cm_s,
                               (unsigned int)target->resolution_mm);
                    }
                }
                shown_frames = frames;
            }
            next_output = make_timeout_time_ms(500U);
        }
        if (time_reached(next_status)) {
            if (connected) {
                printf("STATUS: %s bytes=%" PRIu32 " frames=%" PRIu32
                       " bad_frames=%" PRIu32 "\n", online ? "online" : "offline",
                       bytes, frames, parser.bad_frames);
                if (bytes == 0U) {
                    puts("No UART bytes: check 5V, GND and sensor TX -> GP5.");
                } else if (frames == 0U) {
                    puts("Bytes but no LD2450 reports: check model, baud and wiring.");
                } else if (!online) {
                    puts("Reports stopped: check power and signal connections.");
                }
            }
            next_status = make_timeout_time_ms(5000U);
        }
        tight_loop_contents();
    }
}
