#ifndef FEEDBACK_H
#define FEEDBACK_H

/* Buzzer (PWM on GP22) and the two onboard WS2812 RGB LEDs (PIO, GP18).
 * Tones play from a short note list without blocking: feedback_poll
 * moves to the next note when the current one has finished.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t freq_hz;  /* 0 = silence */
    uint16_t ms;
} feedback_note_t;

typedef enum {
    TONE_BEEP = 0,     /* short confirmation */
    TONE_OK,           /* rising two-note */
    TONE_ERROR,        /* falling, longer */
    TONE_STARTUP,
    TONE_COUNT
} feedback_tone_t;

void feedback_init(void);
void feedback_poll(uint64_t now_us);

/* Starts a tone, replacing any tone still playing. */
void feedback_play(feedback_tone_t tone);
void feedback_play_notes(const feedback_note_t *notes, unsigned int count);
void feedback_tone_hz(uint16_t freq_hz);   /* 0 stops */
bool feedback_playing(void);

/* Colour of one LED, 0..255 per channel, scaled by RGB_LED_BRIGHTNESS.
 * Sent to the LEDs on the next poll.
 */
void feedback_led(unsigned int index, uint8_t r, uint8_t g, uint8_t b);
void feedback_leds(uint8_t r, uint8_t g, uint8_t b);

#endif
