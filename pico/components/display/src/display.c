#include <string.h>
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/time.h"
#include "display.h"
#include "health.h"

#define DISPLAY_SPI    spi0
#define STRIP_PIXELS   (DISPLAY_WIDTH * DISPLAY_STRIP_ROWS)

static uint16_t strip_buf[STRIP_PIXELS];
static display_render_fn renderer;
static void *render_ctx;
static display_sent_fn sent_hook;
static void *sent_ctx;
static display_stats_t stats;
static uint32_t dirty;
static uint32_t urgent;
static int dma_channel = -1;
static bool in_flight;
static uint16_t in_flight_strip;
static uint64_t strip_start_us;
static bool frame_running;
static uint64_t frame_start_us;
static uint16_t next_strip;
static int health_id = -1;

/* ---- Blocking command path (8-bit), used only between strips -------- */

static void write_command(uint8_t value)
{
    gpio_put(DISPLAY_DC_PIN, 0);
    spi_write_blocking(DISPLAY_SPI, &value, 1U);
}

static void write_data(const uint8_t *values, size_t length)
{
    gpio_put(DISPLAY_DC_PIN, 1);
    spi_write_blocking(DISPLAY_SPI, values, length);
}

static void write_data_byte(uint8_t value)
{
    write_data(&value, 1U);
}

static void set_window(uint16_t y0, uint16_t rows)
{
    const uint16_t y1 = (uint16_t)(y0 + rows - 1U);
    const uint8_t columns[] = {0U, 0U, 0U, (uint8_t)(DISPLAY_WIDTH - 1U)};
    const uint8_t lines[] = {(uint8_t)(y0 >> 8), (uint8_t)y0,
                             (uint8_t)(y1 >> 8), (uint8_t)y1};

    write_command(0x2AU);  /* column range */
    write_data(columns, sizeof(columns));
    write_command(0x2BU);  /* row range */
    write_data(lines, sizeof(lines));
    write_command(0x2CU);  /* write pixels */
}

static void spi_8bit(void)
{
    spi_set_format(DISPLAY_SPI, 8U, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
}

static void spi_16bit(void)
{
    /* 16-bit frames send each RGB565 pixel high byte first. */
    spi_set_format(DISPLAY_SPI, 16U, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
}

void display_init(uint32_t spi_hz)
{
    gpio_init(DISPLAY_RES_PIN);
    gpio_set_dir(DISPLAY_RES_PIN, GPIO_OUT);
    gpio_init(DISPLAY_DC_PIN);
    gpio_set_dir(DISPLAY_DC_PIN, GPIO_OUT);
    stats.spi_hz = spi_init(DISPLAY_SPI, spi_hz);
    spi_8bit();
    gpio_set_function(DISPLAY_SCK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(DISPLAY_MOSI_PIN, GPIO_FUNC_SPI);

    /* Jia Shin's init sequence (boot only, so sleeping is fine). */
    gpio_put(DISPLAY_RES_PIN, 1);
    sleep_ms(10U);
    gpio_put(DISPLAY_RES_PIN, 0);
    sleep_ms(10U);
    gpio_put(DISPLAY_RES_PIN, 1);
    sleep_ms(120U);
    write_command(0x01U);  /* software reset */
    sleep_ms(150U);
    write_command(0x11U);  /* exit sleep */
    sleep_ms(120U);
    write_command(0x3AU);  /* pixel format */
    write_data_byte(0x55U);  /* 16-bit colour */
    write_command(0x36U);  /* direction */
    write_data_byte(0x00U);
    write_command(0x21U);  /* inversion on */
    write_command(0x13U);  /* normal mode */
    write_command(0x29U);  /* display on */
    sleep_ms(100U);

    dma_channel = dma_claim_unused_channel(true);
    dma_channel_config cfg = dma_channel_get_default_config(
        (uint)dma_channel);
    channel_config_set_transfer_data_size(&cfg, DMA_SIZE_16);
    channel_config_set_read_increment(&cfg, true);
    channel_config_set_write_increment(&cfg, false);
    channel_config_set_dreq(&cfg, spi_get_dreq(DISPLAY_SPI, true));
    dma_channel_configure((uint)dma_channel, &cfg,
                          &spi_get_hw(DISPLAY_SPI)->dr, strip_buf, 0U,
                          false);
    health_id = health_register("display");
}

uint32_t display_set_spi_hz(uint32_t spi_hz)
{
    /* Only called between strips; wait for the bus to go idle. */
    while (in_flight && (dma_channel_is_busy((uint)dma_channel)
                         || spi_is_busy(DISPLAY_SPI))) {
        tight_loop_contents();
    }
    stats.spi_hz = spi_set_baudrate(DISPLAY_SPI, spi_hz);
    return stats.spi_hz;
}

void display_set_renderer(display_render_fn render, void *ctx)
{
    renderer = render;
    render_ctx = ctx;
}

void display_set_sent_hook(display_sent_fn sent, void *ctx)
{
    sent_hook = sent;
    sent_ctx = ctx;
}

void display_invalidate(uint32_t strip_mask)
{
    strip_mask &= DISPLAY_ALL_STRIPS;
    if (!frame_running && (strip_mask == DISPLAY_ALL_STRIPS)) {
        frame_running = true;
        frame_start_us = time_us_64();
        next_strip = 0U;
    }
    dirty |= strip_mask;
}

void display_invalidate_rows(uint16_t y0, uint16_t rows)
{
    if (rows == 0U) {
        return;
    }
    uint32_t first = y0 / DISPLAY_STRIP_ROWS;
    uint32_t last = ((uint32_t)y0 + rows - 1U) / DISPLAY_STRIP_ROWS;
    uint32_t mask = 0U;
    for (uint32_t strip = first; (strip <= last) && (strip < DISPLAY_STRIPS);
         ++strip) {
        mask |= 1U << strip;
    }
    display_invalidate(mask);
}

void display_invalidate_urgent(uint32_t strip_mask)
{
    strip_mask &= DISPLAY_ALL_STRIPS;
    urgent |= strip_mask;
    dirty |= strip_mask;
}

bool display_busy(void)
{
    return (dirty != 0U) || in_flight;
}

static uint32_t clamp32(uint64_t value)
{
    return (value > 0xFFFFFFFFU) ? 0xFFFFFFFFU : (uint32_t)value;
}

void display_poll(uint64_t now_us)
{
    uint64_t poll_start = time_us_64();

    health_checkin(health_id, now_us);
    if (in_flight) {
        if (dma_channel_is_busy((uint)dma_channel)
            || spi_is_busy(DISPLAY_SPI)) {
            return;
        }
        in_flight = false;
        spi_8bit();
        uint64_t done = time_us_64();
        stats.last_strip_us = clamp32(done - strip_start_us);
        if (stats.last_strip_us > stats.max_strip_us) {
            stats.max_strip_us = stats.last_strip_us;
        }
        ++stats.strips;
        if (sent_hook != NULL) {
            sent_hook(in_flight_strip, done, sent_ctx);
        }
        if (frame_running && (dirty == 0U)) {
            frame_running = false;
            ++stats.frames;
            stats.last_frame_us = clamp32(done - frame_start_us);
            if (stats.last_frame_us > stats.max_frame_us) {
                stats.max_frame_us = stats.last_frame_us;
            }
        }
    }
    if ((dirty == 0U) || (renderer == NULL)) {
        return;
    }
    /* Round-robin from the last strip so one busy strip cannot starve
     * the others.
     */
    uint16_t strip = next_strip;
    if (urgent != 0U) {
        strip = 0U;
        while ((urgent & (1U << strip)) == 0U) {
            ++strip;
        }
        urgent &= ~(1U << strip);
    } else {
        while ((dirty & (1U << strip)) == 0U) {
            strip = (uint16_t)((strip + 1U) % DISPLAY_STRIPS);
        }
        next_strip = (uint16_t)((strip + 1U) % DISPLAY_STRIPS);
    }
    dirty &= ~(1U << strip);

    uint16_t y0 = (uint16_t)(strip * DISPLAY_STRIP_ROWS);
    strip_start_us = time_us_64();
    renderer(strip_buf, y0, DISPLAY_STRIP_ROWS, render_ctx);
    uint32_t render_us = clamp32(time_us_64() - strip_start_us);
    if (render_us > stats.max_render_us) {
        stats.max_render_us = render_us;
    }
    set_window(y0, DISPLAY_STRIP_ROWS);
    gpio_put(DISPLAY_DC_PIN, 1);
    spi_16bit();
    in_flight = true;
    in_flight_strip = strip;
    dma_channel_transfer_from_buffer_now((uint)dma_channel, strip_buf,
                                         STRIP_PIXELS);
    uint32_t poll_us = clamp32(time_us_64() - poll_start);
    if (poll_us > stats.max_poll_us) {
        stats.max_poll_us = poll_us;
    }
}

display_stats_t display_stats(void)
{
    return stats;
}

void display_reset_stats(void)
{
    uint32_t hz = stats.spi_hz;
    memset(&stats, 0, sizeof(stats));
    stats.spi_hz = hz;
}
