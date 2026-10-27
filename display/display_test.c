#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "hardware/spi.h"
#include "pico/stdlib.h"

#define PIN_SCK    6
#define PIN_MOSI   7
#define PIN_RESET 19
#define PIN_DC    28

#define SCREEN_WIDTH  240
#define SCREEN_HEIGHT 240

static void write_command(uint8_t value)
{
    gpio_put(PIN_DC, 0);
    spi_write_blocking(spi0, &value, 1);
}

static void write_data(const uint8_t *values, size_t length)
{
    gpio_put(PIN_DC, 1);
    spi_write_blocking(spi0, values, length);
}

static void write_data_byte(uint8_t value)
{
    write_data(&value, 1);
}

static void set_window(void)
{
    const uint8_t columns[] = {0, 0, 0, SCREEN_WIDTH - 1};
    const uint8_t rows[] = {0, 0, 0, SCREEN_HEIGHT - 1};

    write_command(0x2A);  // Set column range
    write_data(columns, sizeof(columns));

    write_command(0x2B);  // Set row range
    write_data(rows, sizeof(rows));

    write_command(0x2C);  // Start writing pixels
}

static void display_init(void)
{
    gpio_put(PIN_RESET, 1);
    sleep_ms(10);
    gpio_put(PIN_RESET, 0);
    sleep_ms(10);
    gpio_put(PIN_RESET, 1);
    sleep_ms(120);

    write_command(0x01);  // Software reset
    sleep_ms(150);

    write_command(0x11);  // Exit sleep mode
    sleep_ms(120);

    write_command(0x3A);  // Set pixel format
    write_data_byte(0x55); // 16-bit colour

    write_command(0x36);  // Set display direction
    write_data_byte(0x00);

    write_command(0x21);  // Enable display inversion
    write_command(0x13);  // Normal display mode
    write_command(0x29);  // Turn display on
    sleep_ms(100);
}

static void fill_screen(uint16_t colour)
{
    uint8_t row[SCREEN_WIDTH * 2];

    for (int x = 0; x < SCREEN_WIDTH; x++)
    {
        row[x * 2] = (uint8_t)(colour >> 8);
        row[x * 2 + 1] = (uint8_t)(colour & 0xFF);
    }

    set_window();

    for (int y = 0; y < SCREEN_HEIGHT; y++)
    {
        write_data(row, sizeof(row));
    }
}

int main(void)
{
    stdio_init_all();

    gpio_init(PIN_RESET);
    gpio_set_dir(PIN_RESET, GPIO_OUT);

    gpio_init(PIN_DC);
    gpio_set_dir(PIN_DC, GPIO_OUT);

    spi_init(spi0, 1 * 1000 * 1000);
    spi_set_format(spi0, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);

    gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);

    display_init();

    while (true)
    {
        printf("Display test: red\r\n");
        fill_screen(0xF800);
        sleep_ms(1000);

        printf("Display test: green\r\n");
        fill_screen(0x07E0);
        sleep_ms(1000);

        printf("Display test: blue\r\n");
        fill_screen(0x001F);
        sleep_ms(1000);
    }
}