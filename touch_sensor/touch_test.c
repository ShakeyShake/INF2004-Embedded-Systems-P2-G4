#include <stdio.h>
#include "pico/stdlib.h"

#define PIN_TOUCH 27
#define DEBOUNCE_MS 20

int main(void)
{
    stdio_init_all();

    gpio_init(PIN_TOUCH);
    gpio_set_dir(PIN_TOUCH, GPIO_IN);

    sleep_ms(2000);

    int last_state = gpio_get(PIN_TOUCH);

    printf("Touch test ready. Initial state: %s\r\n",
           last_state ? "TOUCHED" : "RELEASED");

    while (true)
    {
        int current_state = gpio_get(PIN_TOUCH);

        if (current_state != last_state)
        {
            sleep_ms(30);  // Ignore very brief signal changes
            current_state = gpio_get(PIN_TOUCH);

            if (current_state != last_state)
            {
                last_state = current_state;
                printf("%s\r\n",
                       last_state ? "TOUCHED" : "RELEASED");
            }
        }

        sleep_ms(10);
    }
}