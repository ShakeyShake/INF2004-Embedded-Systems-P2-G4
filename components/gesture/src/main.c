#include <inttypes.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "gr10_30.h"

#if (GESTURE_I2C_BUS != 0) && (GESTURE_I2C_BUS != 1)
#error "GESTURE_I2C_BUS must be 0 or 1"
#endif
#if ((GESTURE_SDA_PIN % 4) != (GESTURE_I2C_BUS * 2)) \
    || ((GESTURE_SCL_PIN % 4) != (GESTURE_I2C_BUS * 2 + 1)) \
    || (GESTURE_SDA_PIN > 29) || (GESTURE_SCL_PIN > 29) \
    || (GESTURE_SDA_PIN < 0) || (GESTURE_SCL_PIN < 0)
#error "Pins do not match the selected RP2040 I2C controller"
#endif
#if (GESTURE_INT_PIN < -1) || (GESTURE_INT_PIN > 29) \
    || (GESTURE_INT_PIN == GESTURE_SDA_PIN) \
    || (GESTURE_INT_PIN == GESTURE_SCL_PIN)
#error "INT1 must use a separate GPIO, or -1 to disable interrupts"
#endif

#if GESTURE_INT_PIN >= 0
static volatile uint32_t interrupt_count;

static void gesture_isr(uint gpio, uint32_t events)
{
    if ((gpio == GESTURE_INT_PIN)
        && ((events & GPIO_IRQ_EDGE_FALL) != 0U))
    {
        ++interrupt_count;
    }
}
#endif

static void print_help(void)
{
    puts("\nLOCKINA GR10-30 component test v1.0 (USB console)");
    printf("I2C%d: SDA=GP%d SCL=GP%d, 100 kHz, address=0x73\n",
           GESTURE_I2C_BUS, GESTURE_SDA_PIN, GESTURE_SCL_PIN);
#if GESTURE_INT_PIN >= 0
    printf("INT1=GP%d, falling edge; 100 ms polling fallback.\n",
           GESTURE_INT_PIN);
#else
    puts("Polling every 10 ms; no interrupt wire required.");
#endif
    puts("Commands: d=directions, w=directions+wave, r=directions+rotation");
    puts("          o=hover only, s=scan, h=help (no Enter required)");
    puts("Start with a flat hand 10-20 cm in front; move one way at a time.");
    puts("FORWARD means toward sensor; BACKWARD means away.");
}

static void scan_bus(i2c_inst_t *bus)
{
    puts("Scanning I2C addresses 0x08-0x77...");
    unsigned int found = 0U;
    for (uint8_t address = 0x08U; address < 0x78U; ++address)
    {
        uint8_t value;
        if (i2c_read_timeout_us(bus, address, &value, 1U,
                                false, 10000U) == 1)
        {
            printf("  Found 0x%02X%s\n", address,
                   (address == GR10_ADDRESS) ? " (expected GR10-30)" : "");
            ++found;
        }
    }
    printf("Scan complete: %u device(s).\n", found);
}

static void print_gestures(uint16_t mask)
{
    static const struct
    {
        uint16_t bit;
        const char *name;
    } names[] = {
        {GR10_UP, "UP"}, {GR10_DOWN, "DOWN"},
        {GR10_LEFT, "LEFT"}, {GR10_RIGHT, "RIGHT"},
        {GR10_FORWARD, "FORWARD"}, {GR10_BACKWARD, "BACKWARD"},
        {GR10_CLOCKWISE, "CLOCKWISE"},
        {GR10_COUNTERCLOCKWISE, "COUNTERCLOCKWISE"},
        {GR10_WAVE, "WAVE"}, {GR10_HOVER, "HOVER"},
        {GR10_UNKNOWN, "UNKNOWN"},
        {GR10_CLOCKWISE_CONT, "CLOCKWISE_CONTINUOUS"},
        {GR10_COUNTERCLOCK_CONT, "COUNTERCLOCKWISE_CONTINUOUS"}
    };
    for (size_t index = 0U; index < sizeof(names) / sizeof(names[0]);
         ++index)
    {
        if ((mask & names[index].bit) != 0U)
        {
            printf(" %s", names[index].name);
        }
    }
    putchar('\n');
}

int main(void)
{
    stdio_init_all();
    i2c_inst_t *bus = (GESTURE_I2C_BUS == 0) ? i2c0 : i2c1;
    i2c_init(bus, 100000U);
    gpio_set_function(GESTURE_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(GESTURE_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(GESTURE_SDA_PIN);
    gpio_pull_up(GESTURE_SCL_PIN);
#if GESTURE_INT_PIN >= 0
    gpio_init(GESTURE_INT_PIN);
    gpio_set_dir(GESTURE_INT_PIN, GPIO_IN);
    gpio_pull_up(GESTURE_INT_PIN);
    gpio_set_irq_enabled_with_callback(GESTURE_INT_PIN,
                                      GPIO_IRQ_EDGE_FALL, true,
                                      &gesture_isr);
    uint32_t handled_interrupts = 0U;
#endif
    const gr10_t sensor = {bus, GR10_ADDRESS, 10000U};
    uint16_t enabled = GR10_DIRECTIONS;
    uint32_t events = 0U;
    uint32_t errors = 0U;
    bool online = false;
    bool was_connected = false;
    absolute_time_t next_retry = make_timeout_time_ms(500U);
    absolute_time_t next_status = make_timeout_time_ms(5000U);
    absolute_time_t next_poll = get_absolute_time();

    for (;;)
    {
        bool connected = stdio_usb_connected();
        if (connected && !was_connected)
        {
            print_help();
            printf("Sensor %s; enabled=0x%04X\n",
                   online ? "online" : "waiting", enabled);
        }
        was_connected = connected;

        int command = getchar_timeout_us(0U);
        uint16_t requested = enabled;
        switch (command)
        {
            case 'd': requested = GR10_DIRECTIONS; break;
            case 'w': requested = GR10_DIRECTIONS | GR10_WAVE; break;
            case 'r': requested = GR10_DIRECTIONS | GR10_ROTATIONS; break;
            case 'o': requested = GR10_HOVER; break;
            case 's': scan_bus(bus); break;
            case 'h': print_help(); break;
            default: break;
        }
        if (requested != enabled)
        {
            enabled = requested;
            online = false;
            next_retry = get_absolute_time();
        }

        if (!online && time_reached(next_retry))
        {
            uint16_t product_id;
            if (gr10_probe(&sensor, &product_id)
                && gr10_enable(&sensor, enabled))
            {
                sleep_ms(50U);
                online = true;
                printf("GR10-30 OK: VID=0x3343 PID=0x%04X "
                       "enabled=0x%04X\n", product_id, enabled);
            }
            else
            {
                ++errors;
                printf("Sensor not ready (errors=%" PRIu32 "). "
                       "Check I2C mode, SDA/GP%d, SCL/GP%d, "
                       "3V3 and GND. Retrying in 2 s.\n",
                       errors, GESTURE_SDA_PIN, GESTURE_SCL_PIN);
            }
            next_retry = make_timeout_time_ms(2000U);
        }

        bool poll_due = time_reached(next_poll);
#if GESTURE_INT_PIN >= 0
        /* Snapshot before the I2C read: an edge arriving during that read
         * remains visible on the next loop. All bus access stays here.
         */
        uint32_t pending_interrupts = interrupt_count;
        poll_due = poll_due || (pending_interrupts != handled_interrupts);
#endif
        if (online && poll_due)
        {
#if GESTURE_INT_PIN >= 0
            handled_interrupts = pending_interrupts;
            next_poll = make_timeout_time_ms(100U);
#else
            next_poll = make_timeout_time_ms(10U);
#endif
            uint16_t gestures;
            if (!gr10_poll(&sensor, &gestures))
            {
                ++errors;
                online = false;
                next_retry = make_timeout_time_ms(2000U);
                puts("I2C read failed; sensor will be probed again.");
            }
            else if (gestures != 0U)
            {
                ++events;
                printf("[%" PRIu32 " ms] event=%" PRIu32 " raw=0x%04X",
                       to_ms_since_boot(get_absolute_time()),
                       events, gestures);
                print_gestures(gestures);
            }
        }

        if (time_reached(next_status))
        {
            printf("STATUS: %s events=%" PRIu32 " errors=%" PRIu32 "\n",
                   online ? "online" : "offline", events, errors);
#if GESTURE_INT_PIN >= 0
            printf("INT1 falling edges=%" PRIu32 " level=%d\n",
                   interrupt_count, gpio_get(GESTURE_INT_PIN));
#endif
            next_status = make_timeout_time_ms(5000U);
        }
        sleep_ms(10U);
    }
}
