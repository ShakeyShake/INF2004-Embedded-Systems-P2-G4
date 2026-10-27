#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "chiikawa_images.h"

#define PIN_SCK     6
#define PIN_MOSI    7
#define PIN_RESET  19
#define PIN_DC     28
#define PIN_TOUCH  27

#define DEBOUNCE_MS 20
#define SPI_BAUD_HZ 1000000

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

static void set_full_screen_window(void)
{
    const uint8_t columns[] = {0, 0, 0, CHIIKAWA_IMAGE_WIDTH - 1};
    const uint8_t rows[] = {0, 0, 0, CHIIKAWA_IMAGE_HEIGHT - 1};

    write_command(0x2A);
    write_data(columns, sizeof(columns));
    write_command(0x2B);
    write_data(rows, sizeof(rows));
    write_command(0x2C);
}

static void display_init(void)
{
    gpio_put(PIN_RESET, 1);
    sleep_ms(10);
    gpio_put(PIN_RESET, 0);
    sleep_ms(10);
    gpio_put(PIN_RESET, 1);
    sleep_ms(120);

    write_command(0x01);
    sleep_ms(150);
    write_command(0x11);
    sleep_ms(120);
    write_command(0x3A);
    write_data_byte(0x55);
    write_command(0x36);
    write_data_byte(0x00);
    write_command(0x21);
    write_command(0x13);
    write_command(0x29);
    sleep_ms(100);
}

static void draw_image(uint8_t image_index)
{
    uint8_t row[CHIIKAWA_IMAGE_WIDTH * 2];
    set_full_screen_window();

    for (uint16_t y = 0; y < CHIIKAWA_IMAGE_HEIGHT; y++)
    {
        for (uint16_t x = 0; x < CHIIKAWA_IMAGE_WIDTH; x++)
        {
            uint16_t colour = chiikawa_images[image_index]
                [y * CHIIKAWA_IMAGE_WIDTH + x];
            row[x * 2] = (uint8_t)(colour >> 8);
            row[x * 2 + 1] = (uint8_t)(colour & 0xFF);
        }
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

    gpio_init(PIN_TOUCH);
    gpio_set_dir(PIN_TOUCH, GPIO_IN);
    gpio_pull_down(PIN_TOUCH);

    spi_init(spi0, SPI_BAUD_HZ);
    spi_set_format(spi0, 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);

    sleep_ms(2000);
    display_init();

    uint8_t image_index = 0;
    draw_image(image_index);
    printf("Image 1 displayed. Touch GP27 to cycle through the images.\r\n");

    bool stable_touched = false;
    bool candidate_touched = false;
    absolute_time_t candidate_since = get_absolute_time();

    while (true)
    {
        bool sampled_touched = (gpio_get(PIN_TOUCH) != 0);

        if (sampled_touched != candidate_touched)
        {
            candidate_touched = sampled_touched;
            candidate_since = get_absolute_time();
        }

        int64_t stable_for_us =
            absolute_time_diff_us(candidate_since, get_absolute_time());

        if (candidate_touched != stable_touched &&
            stable_for_us >= DEBOUNCE_MS * 1000)
        {
            stable_touched = candidate_touched;

            if (stable_touched)
            {
                image_index = (image_index + 1) % CHIIKAWA_IMAGE_COUNT;
                absolute_time_t update_started = get_absolute_time();
                draw_image(image_index);
                uint32_t update_ms = (uint32_t)(
                    absolute_time_diff_us(update_started, get_absolute_time()) / 1000);
                printf("Displayed image %u; full-screen update took about %u ms.\r\n",
                       (unsigned int)(image_index + 1), (unsigned int)update_ms);
            }
        }

        sleep_ms(5);
    }
}
