#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "feedback.h"
#include "health.h"
#include "lockina_config.h"
#include "ws2812.pio.h"

#define WS2812_HZ        800000U
#define LED_MIN_GAP_US   10000U  /* > 50 us latch, and rate-limits */
#define MAX_NOTES        8U

static const feedback_note_t tone_beep[] = {{2000U, 60U}};
static const feedback_note_t tone_ok[] = {{1500U, 70U}, {2500U, 90U}};
static const feedback_note_t tone_error[] = {
    {800U, 150U}, {0U, 60U}, {500U, 300U}
};
static const feedback_note_t tone_startup[] = {
    {1000U, 60U}, {1500U, 60U}, {2000U, 80U}
};

static uint buzzer_slice;
static feedback_note_t notes[MAX_NOTES];
static unsigned int note_count;
static unsigned int note_index;
static bool note_running;
static uint64_t note_end_us;

static PIO led_pio = pio0;
static uint led_sm;
static uint32_t led_grb[RGB_LED_COUNT];
static bool led_dirty;
static uint64_t led_next_us;
static int health_id = -1;

static void buzzer_init(void)
{
    /* 1 MHz PWM tick from clk_sys, integer 8.4 divider. */
    uint32_t div16 = (uint32_t)(((uint64_t)clock_get_hz(clk_sys) * 16U)
                                / 1000000U);
    buzzer_slice = pwm_gpio_to_slice_num(BUZZER_PIN);
    pwm_set_clkdiv_int_frac(buzzer_slice, (uint8_t)(div16 / 16U),
                            (uint8_t)(div16 % 16U));
    pwm_set_gpio_level(BUZZER_PIN, 0U);
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_PWM);
    pwm_set_enabled(buzzer_slice, true);
}

void feedback_tone_hz(uint16_t freq_hz)
{
    if ((freq_hz < 20U) || (freq_hz > 20000U)) {
        pwm_set_gpio_level(BUZZER_PIN, 0U);
        return;
    }
    uint32_t wrap = (1000000U / freq_hz) - 1U;
    pwm_set_wrap(buzzer_slice, (uint16_t)wrap);
    pwm_set_gpio_level(BUZZER_PIN,
                       (uint16_t)((wrap * BUZZER_VOLUME_PCT) / 200U));
}

static void leds_init(void)
{
    uint offset = pio_add_program(led_pio, &ws2812_program);
    led_sm = (uint)pio_claim_unused_sm(led_pio, true);
    pio_gpio_init(led_pio, RGB_LED_PIN);
    pio_sm_set_consecutive_pindirs(led_pio, led_sm, RGB_LED_PIN, 1U, true);
    pio_sm_config cfg = ws2812_program_get_default_config(offset);
    sm_config_set_sideset_pins(&cfg, RGB_LED_PIN);
    sm_config_set_out_shift(&cfg, false, true, 24U);
    sm_config_set_fifo_join(&cfg, PIO_FIFO_JOIN_TX);
    /* clk_sys / (800 kHz * 10 cycles per bit), 16.8 fixed point. */
    uint32_t cycles = WS2812_HZ * (ws2812_T1 + ws2812_T2 + ws2812_T3);
    uint32_t div256 = (uint32_t)(((uint64_t)clock_get_hz(clk_sys) * 256U)
                                 / cycles);
    sm_config_set_clkdiv_int_frac(&cfg, (uint16_t)(div256 / 256U),
                                  (uint8_t)(div256 % 256U));
    pio_sm_init(led_pio, led_sm, offset, &cfg);
    pio_sm_set_enabled(led_pio, led_sm, true);
    led_dirty = true;
}

void feedback_init(void)
{
    buzzer_init();
    leds_init();
    health_id = health_register("feedback");
}

void feedback_play_notes(const feedback_note_t *list, unsigned int count)
{
    if (count > MAX_NOTES) {
        count = MAX_NOTES;
    }
    for (unsigned int index = 0U; index < count; ++index) {
        notes[index] = list[index];
    }
    note_count = count;
    note_index = 0U;
    note_running = false;
}

void feedback_play(feedback_tone_t tone)
{
    switch (tone) {
    case TONE_BEEP:
        feedback_play_notes(tone_beep, 1U);
        break;
    case TONE_OK:
        feedback_play_notes(tone_ok, 2U);
        break;
    case TONE_ERROR:
        feedback_play_notes(tone_error, 3U);
        break;
    case TONE_STARTUP:
        feedback_play_notes(tone_startup, 3U);
        break;
    default:
        break;
    }
}

bool feedback_playing(void)
{
    return note_index < note_count;
}

static uint8_t scale(uint8_t value)
{
    return (uint8_t)(((uint32_t)value * RGB_LED_BRIGHTNESS) / 255U);
}

void feedback_led(unsigned int index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index >= RGB_LED_COUNT) {
        return;
    }
    led_grb[index] = ((uint32_t)scale(g) << 16) | ((uint32_t)scale(r) << 8)
        | (uint32_t)scale(b);
    led_dirty = true;
}

void feedback_leds(uint8_t r, uint8_t g, uint8_t b)
{
    for (unsigned int index = 0U; index < RGB_LED_COUNT; ++index) {
        feedback_led(index, r, g, b);
    }
}

void feedback_poll(uint64_t now_us)
{
    health_checkin(health_id, now_us);
    if (note_index < note_count) {
        if (!note_running) {
            feedback_tone_hz(notes[note_index].freq_hz);
            note_end_us = now_us + ((uint64_t)notes[note_index].ms * 1000U);
            note_running = true;
        } else if (now_us >= note_end_us) {
            note_running = false;
            ++note_index;
            if (note_index >= note_count) {
                feedback_tone_hz(0U);
            }
        }
    }
    /* The joined TX FIFO holds 8 words, so 2 LEDs never block. */
    if (led_dirty && (now_us >= led_next_us)
        && pio_sm_is_tx_fifo_empty(led_pio, led_sm)) {
        for (unsigned int index = 0U; index < RGB_LED_COUNT; ++index) {
            pio_sm_put(led_pio, led_sm, led_grb[index] << 8);
        }
        led_dirty = false;
        led_next_us = now_us + LED_MIN_GAP_US;
    }
}
