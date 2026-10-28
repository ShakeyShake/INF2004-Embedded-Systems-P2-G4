#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico/time.h"
#include "event_queue.h"
#include "health.h"
#include "lockina_config.h"
#include "touch.h"

static debounce_t db;
static int health_id = -1;
static volatile uint32_t isr_edges;
static volatile uint64_t isr_first_edge_us;
static volatile int marker_pin = -1;
static uint32_t total_edges;

static bool read_pressed(void)
{
    bool level = gpio_get(TOUCH_PIN);
    return TOUCH_ACTIVE_HIGH ? level : !level;
}

/* ISR: count the edge and remember when the first one happened. */
static void touch_isr(void)
{
    uint32_t events = gpio_get_irq_event_mask(TOUCH_PIN);
    if ((events & (GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL)) == 0U) {
        return;
    }
    gpio_acknowledge_irq(TOUCH_PIN, events);
    if (isr_edges == 0U) {
        isr_first_edge_us = time_us_64();
    }
    ++isr_edges;
    uint32_t press_edge = TOUCH_ACTIVE_HIGH ? GPIO_IRQ_EDGE_RISE
                                            : GPIO_IRQ_EDGE_FALL;
    if ((marker_pin >= 0) && ((events & press_edge) != 0U)) {
        gpio_put((uint)marker_pin, true);
    }
}

void touch_init(void)
{
    gpio_init(TOUCH_PIN);
    gpio_set_dir(TOUCH_PIN, GPIO_IN);
    /* TTP223 drives the line both ways; the pull only matters if the
     * module is unplugged, so the input reads "not touched".
     */
    if (TOUCH_ACTIVE_HIGH) {
        gpio_pull_down(TOUCH_PIN);
    } else {
        gpio_pull_up(TOUCH_PIN);
    }
    debounce_init(&db, INPUT_DEBOUNCE_US);
    gpio_add_raw_irq_handler(TOUCH_PIN, touch_isr);
    gpio_set_irq_enabled(TOUCH_PIN, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL,
                         true);
    irq_set_enabled(IO_IRQ_BANK0, true);
    health_id = health_register("touch");
}

void touch_set_marker(int pin)
{
    if (pin >= 0) {
        gpio_init((uint)pin);
        gpio_set_dir((uint)pin, GPIO_OUT);
        gpio_put((uint)pin, false);
    }
    marker_pin = pin;
}

void touch_poll(uint64_t now_us)
{
    uint32_t saved = save_and_disable_interrupts();
    uint32_t edges = isr_edges;
    uint64_t edge_us = isr_first_edge_us;
    isr_edges = 0U;
    restore_interrupts(saved);

    total_edges += edges;
    switch (debounce_update(&db, read_pressed(), edges, edge_us, now_us)) {
    case DB_EVENT_PRESS:
        (void)events_post_simple(EV_TOUCH_PRESS, 0U, (int32_t)db.bounces,
                                 0, db.press_start_us);
        break;
    case DB_EVENT_RELEASE:
        (void)events_post_simple(EV_TOUCH_RELEASE, 0U, 0, 0, now_us);
        break;
    default:
        break;
    }
    health_checkin(health_id, now_us);
}

bool touch_level(void)
{
    return read_pressed();
}

const debounce_t *touch_debounce(void)
{
    return &db;
}

uint32_t touch_irq_edges(void)
{
    return total_edges;
}
