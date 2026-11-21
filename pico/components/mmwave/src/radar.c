#include <string.h>
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/uart.h"
#include "event_queue.h"
#include "health.h"
#include "lockina_config.h"
#include "radar.h"
#include "ring_buffer.h"

#define RADAR_UART        ((RADAR_UART_INDEX == 0) ? uart0 : uart1)
#define RADAR_IRQ         ((RADAR_UART_INDEX == 0) ? UART0_IRQ : UART1_IRQ)
#define DRAIN_PER_POLL    512U
#define REPORT_SLOTS      8U

static uint8_t ring_storage[RADAR_RX_RING_BYTES];
static ring_buffer_t ring;
static ld2450_parser_t parser;
static ld2450_report_t reports[REPORT_SLOTS];
static uint64_t report_times[REPORT_SLOTS];
static uint32_t report_head;
static uint32_t report_tail;
static radar_stats_t stats;
static uint32_t frames_this_second;
static uint64_t second_start_us;
static uint64_t last_frame_us;
static bool fault_posted;
static uint64_t silent_since_us;   /* last frame before the fault */
static int health_id = -1;

/* ISR: copy bytes only. */
static void radar_isr(void)
{
    while (uart_is_readable(RADAR_UART)) {
        (void)ring_put(&ring, (uint8_t)uart_get_hw(RADAR_UART)->dr);
    }
}

void radar_init(void)
{
    (void)ring_init(&ring, ring_storage, sizeof(ring_storage));
    memset(&parser, 0, sizeof(parser));
    (void)uart_init(RADAR_UART, RADAR_BAUD);
    uart_set_hw_flow(RADAR_UART, false, false);
    uart_set_format(RADAR_UART, 8U, 1U, UART_PARITY_NONE);
    uart_set_fifo_enabled(RADAR_UART, true);
    /* GP4 stays an input so no byte can ever reach the radar. */
    gpio_init(RADAR_TX_PIN);
    gpio_set_dir(RADAR_TX_PIN, GPIO_IN);
    gpio_set_function(RADAR_RX_PIN, GPIO_FUNC_UART);
    irq_set_exclusive_handler(RADAR_IRQ, radar_isr);
    irq_set_enabled(RADAR_IRQ, true);
    uart_set_irq_enables(RADAR_UART, true, false);
    health_id = health_register("radar");
}

static void store_report(const ld2450_report_t *report, uint64_t now_us)
{
    if ((report_head - report_tail) >= REPORT_SLOTS) {
        ++report_tail;
        ++stats.reports_dropped;
    }
    reports[report_head % REPORT_SLOTS] = *report;
    report_times[report_head % REPORT_SLOTS] = now_us;
    ++report_head;
}

void radar_poll(uint64_t now_us)
{
    ld2450_report_t report;
    uint8_t byte;

    if (second_start_us == 0U) {
        second_start_us = now_us;
        last_frame_us = now_us;
    }
    for (unsigned int count = 0U;
         (count < DRAIN_PER_POLL) && ring_get(&ring, &byte); ++count) {
        ++stats.bytes;
        if (ld2450_feed(&parser, byte, &report)) {
            ++stats.frames;
            ++frames_this_second;
            last_frame_us = now_us;
            store_report(&report, now_us);
        }
    }
    stats.bad_frames = parser.bad_frames;
    stats.overflow_bytes = ring.overflow;
    stats.ring_high_water = ring.high_water;
    if ((now_us - second_start_us) >= 1000000U) {
        stats.fps = frames_this_second;
        frames_this_second = 0U;
        second_start_us = now_us;
    }
    bool silent = (now_us - last_frame_us) >= (RADAR_FAULT_MS * 1000ULL);
    if (silent && !fault_posted) {
        fault_posted = true;
        silent_since_us = last_frame_us;
        stats.online = false;
        ++stats.faults;
        (void)events_post_simple(EV_RADAR_FAULT, 0U, 0, 0, now_us);
    } else if (!silent && fault_posted) {
        fault_posted = false;
        uint32_t ms = (uint32_t)((now_us - silent_since_us) / 1000U);
        stats.fault_ms_total += ms;
        if (ms > stats.fault_ms_max) {
            stats.fault_ms_max = ms;
        }
        stats.online = true;
        (void)events_post_simple(EV_RADAR_OK, 0U, 0, 0, now_us);
    } else if (!silent) {
        stats.online = (stats.frames > 0U);
    }
    health_checkin(health_id, now_us);
}

bool radar_next_report(ld2450_report_t *report, uint64_t *t_us)
{
    if (report_head == report_tail) {
        return false;
    }
    *report = reports[report_tail % REPORT_SLOTS];
    if (t_us != NULL) {
        *t_us = report_times[report_tail % REPORT_SLOTS];
    }
    ++report_tail;
    return true;
}

radar_stats_t radar_stats(void)
{
    return stats;
}

void radar_reset_stats(void)
{
    bool online = stats.online;
    uint32_t faults = stats.faults;
    uint32_t fault_ms_total = stats.fault_ms_total;
    uint32_t fault_ms_max = stats.fault_ms_max;
    memset(&stats, 0, sizeof(stats));
    stats.online = online;
    stats.faults = faults;
    stats.fault_ms_total = fault_ms_total;
    stats.fault_ms_max = fault_ms_max;
    parser.bad_frames = 0U;
    ring.overflow = 0U;
    ring.high_water = 0U;
    report_tail = report_head;
}
