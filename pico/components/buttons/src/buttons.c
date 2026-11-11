#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico/time.h"
#include "buttons.h"
#include "health.h"
#include "lockina_config.h"

#define BUTTON_COUNT 2U
#define BUTTON_A_HOLD_US 3000000ULL

static bool button_a_hold_sent = false;

static const uint pins[BUTTON_COUNT] = {BUTTON_A_PIN, BUTTON_B_PIN};
static debounce_t db[BUTTON_COUNT];
static volatile uint32_t isr_edges[BUTTON_COUNT];
static volatile uint64_t isr_first_edge_us[BUTTON_COUNT];
static int health_id = -1;

static void buttons_isr(void)
{
    for (unsigned int index = 0U; index < BUTTON_COUNT; ++index) {
        uint32_t events = gpio_get_irq_event_mask(pins[index]);
        if ((events & (GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL)) != 0U) {
            gpio_acknowledge_irq(pins[index], events);
            if (isr_edges[index] == 0U) {
                isr_first_edge_us[index] = time_us_64();
            }
            ++isr_edges[index];
        }
    }
}

void buttons_init(void)
{
    for (unsigned int index = 0U; index < BUTTON_COUNT; ++index) {
        gpio_init(pins[index]);
        gpio_set_dir(pins[index], GPIO_IN);
        gpio_pull_up(pins[index]);
        debounce_init(&db[index], INPUT_DEBOUNCE_US);
    }
    /* One shared handler for both pins: adding it twice would fail. */
    gpio_add_raw_irq_handler_masked((1U << BUTTON_A_PIN)
                                    | (1U << BUTTON_B_PIN), buttons_isr);
    for (unsigned int index = 0U; index < BUTTON_COUNT; ++index) {
        gpio_set_irq_enabled(pins[index],
                             GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);
    }
    irq_set_enabled(IO_IRQ_BANK0, true);
    health_id = health_register("buttons");
}

bool buttons_level(button_id_t button)
{
    return !gpio_get(pins[(unsigned int)button % BUTTON_COUNT]);
}

void buttons_poll(uint64_t now_us)
{
    for (unsigned int index = 0U; index < BUTTON_COUNT; ++index) {
        uint32_t saved = save_and_disable_interrupts();
        uint32_t edges = isr_edges[index];
        uint64_t edge_us = isr_first_edge_us[index];
        isr_edges[index] = 0U;
        restore_interrupts(saved);

        bool pressed = !gpio_get(pins[index]);
        switch (debounce_update(&db[index], pressed, edges, edge_us,
                                now_us)) {
        case DB_EVENT_PRESS:
            (void)events_post_simple(EV_BUTTON_PRESS, (uint16_t)index, 0, 0,
                                     db[index].press_start_us);
            break;
        case DB_EVENT_RELEASE:
            if (index == BUTTON_A) {
                button_a_hold_sent = false;
            }
            (void)events_post_simple(EV_BUTTON_RELEASE, (uint16_t)index, 0,
                                     0, now_us);
            break;
        default:
            break;
        }

        if ((index == BUTTON_A) && pressed && !button_a_hold_sent
            && (db[index].state == DB_PRESSED)
            && (now_us >= db[index].press_start_us)
            && ((now_us - db[index].press_start_us) >= BUTTON_A_HOLD_US)) {
            button_a_hold_sent =
                events_post_simple(EV_BUTTON_A_HOLD, BUTTON_A, 0, 0, now_us);
        }
    }
    health_checkin(health_id, now_us);
}

const debounce_t *buttons_debounce(button_id_t button)
{
    return &db[(unsigned int)button % BUTTON_COUNT];
}
