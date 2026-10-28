/* Host tests for the hardware-free Pico modules. */
#include <assert.h>
#include <stdio.h>
#include "debounce.h"
#include "event_queue.h"
#include "lockina_config.h"
#include "ring_buffer.h"
#include "servo_math.h"

static void test_ring(void)
{
    uint8_t storage[8];
    ring_buffer_t ring;
    uint8_t byte = 0U;

    assert(!ring_init(&ring, storage, 6U));
    assert(ring_init(&ring, storage, 8U));
    for (uint8_t i = 0U; i < 8U; ++i) {
        assert(ring_put(&ring, i));
    }
    assert(!ring_put(&ring, 99U));
    assert(ring.overflow == 1U && ring.high_water == 8U);
    assert(ring_get(&ring, &byte) && byte == 0U);
    assert(ring_put(&ring, 8U));
    for (uint8_t i = 1U; i <= 8U; ++i) {
        assert(ring_get(&ring, &byte) && byte == i);
    }
    assert(!ring_get(&ring, &byte));
    /* Indices wrap through 2^32 without losing the count. */
    ring.head = 0xFFFFFFFEU;
    ring.tail = 0xFFFFFFFEU;
    assert(ring_put(&ring, 1U) && ring_put(&ring, 2U) && ring_put(&ring, 3U));
    assert(ring_used(&ring) == 3U && ring_free(&ring) == 5U);
    assert(ring_get(&ring, &byte) && byte == 1U);
}

static void test_events(void)
{
    event_t event;

    events_init();
    assert(!events_get(&event));
    for (unsigned int i = 0U; i < EVENT_QUEUE_SLOTS; ++i) {
        assert(events_post_simple(EV_GESTURE, (uint16_t)i, 0, 0, 0U));
    }
    /* A full inbox drops and counts; the producer does not wait. */
    assert(!events_post_simple(EV_TOUCH_PRESS, 0U, 0, 0, 0U));
    assert(events_stats().dropped == 1U);
    assert(events_stats().high_water == EVENT_QUEUE_SLOTS);
    for (unsigned int i = 0U; i < EVENT_QUEUE_SLOTS; ++i) {
        assert(events_get(&event) && event.arg == i);
    }
    assert(events_pending() == 0U);
}

static void test_debounce(void)
{
    debounce_t db;
    const uint32_t ms = 1000U;
    uint64_t t = 1000000U;

    debounce_init(&db, 20U * ms);
    /* Bouncy press: edges at 0, 3 and 6 ms restart the 20 ms timer. */
    assert(debounce_update(&db, true, 1U, t, t) == DB_EVENT_NONE);
    assert(debounce_update(&db, false, 1U, 0U, t + 3U * ms) == 0);
    assert(debounce_update(&db, true, 1U, 0U, t + 6U * ms) == 0);
    assert(debounce_update(&db, true, 0U, 0U, t + 25U * ms) == 0);
    assert(debounce_update(&db, true, 0U, 0U, t + 26U * ms)
           == DB_EVENT_PRESS);
    assert(db.bounces == 2U && db.press_start_us == t);
    /* Holding produces no more events. */
    assert(debounce_update(&db, true, 0U, 0U, t + 500U * ms) == 0);
    /* Release with one bounce. */
    t += 1000U * ms;
    assert(debounce_update(&db, false, 1U, t, t) == 0);
    assert(debounce_update(&db, false, 1U, 0U, t + 2U * ms) == 0);
    assert(debounce_update(&db, false, 0U, 0U, t + 23U * ms)
           == DB_EVENT_RELEASE);
    /* A 5 ms glitch never becomes a press. */
    t += 1000U * ms;
    assert(debounce_update(&db, true, 1U, t, t) == 0);
    assert(debounce_update(&db, false, 1U, 0U, t + 5U * ms) == 0);
    assert(debounce_update(&db, false, 0U, 0U, t + 30U * ms) == 0);
    assert(db.state == DB_RELEASED && db.presses == 1U);
    /* A missed IRQ is still caught by the level. */
    t += 1000U * ms;
    assert(debounce_update(&db, true, 0U, 0U, t) == 0);
    assert(debounce_update(&db, true, 0U, 0U, t + 20U * ms)
           == DB_EVENT_PRESS);
}

static void test_servo(void)
{
    servo_cal_t cal = {1500, 11, 1, 450, 500, 2500};

    assert(servo_ddeg_to_us(&cal, 0) == 1500U);
    assert(servo_ddeg_to_us(&cal, 100) == 1610U);
    assert(servo_ddeg_to_us(&cal, -100) == 1390U);
    assert(servo_ddeg_to_us(&cal, 5) == 1505U);
    assert(servo_ddeg_to_us(&cal, -5) == 1495U);
    /* NFR16 clamp at +/-45 deg. */
    assert(servo_ddeg_to_us(&cal, 900) == 1995U);
    assert(servo_ddeg_to_us(&cal, -900) == 1005U);
    cal.sign = -1;
    assert(servo_ddeg_to_us(&cal, 100) == 1390U);
    cal.limit_ddeg = 1800;
    cal.us_per_deg = 20;
    assert(servo_ddeg_to_us(&cal, 1800) == 500U);

    /* 60 deg/s in 20 ms steps = 12 ddeg per step. */
    servo_ramp_t ramp;
    servo_ramp_init(&ramp, 0, 60, 20U, false);
    assert(ramp.max_step_ddeg == 12);
    servo_ramp_set_target(&ramp, 300);
    unsigned int steps = 0U;
    while (servo_ramp_step(&ramp)) {
        ++steps;
        assert(ramp.current_ddeg <= 300);
    }
    assert(ramp.current_ddeg == 300 && steps == 24U);
    /* Ease takes longer, never overshoots, and moves every step. */
    servo_ramp_init(&ramp, 300, 60, 20U, true);
    servo_ramp_set_target(&ramp, -300);
    int32_t previous = ramp.current_ddeg;
    unsigned int eased = 0U;
    while (servo_ramp_step(&ramp)) {
        assert(ramp.current_ddeg < previous);
        assert(previous - ramp.current_ddeg <= 12);
        previous = ramp.current_ddeg;
        ++eased;
    }
    assert(ramp.current_ddeg == -300 && eased > 50U);
    assert(!servo_ramp_moving(&ramp));
}

int main(void)
{
    test_ring();
    test_events();
    test_debounce();
    test_servo();
    puts("Pure module tests passed.");
    return 0;
}
