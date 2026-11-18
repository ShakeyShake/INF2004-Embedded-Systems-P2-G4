/* Host tests for the gesture turn rule (components/gesture). */
#include <assert.h>
#include <stdio.h>
#include "gesture_confirm.h"

#define MS 1000ULL

static gesture_confirm_t make(uint32_t count, uint64_t window_ms,
                              uint64_t gap_ms)
{
    gesture_confirm_cfg_t cfg = {count, window_ms * MS, gap_ms * MS};
    gesture_confirm_t gc;
    gesture_confirm_init(&gc, &cfg);
    return gc;
}

static void test_two_same_way_fire(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 0U);
    assert(gesture_confirm_feed(&gc, 1, false, 10000U * MS) == GC_COUNTED);
    assert(gesture_confirm_feed(&gc, 1, false, 11000U * MS) == GC_FIRE);
    /* the run is cleared: the next one starts again */
    assert(gesture_confirm_feed(&gc, 1, false, 11500U * MS) == GC_COUNTED);
    assert(gc.fired == 1U);
}

static void test_single_never_fires(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 0U);
    uint64_t t = 10000U * MS;
    for (int i = 0; i < 10; ++i) {
        t += 3500U * MS;   /* always outside the window */
        assert(gesture_confirm_feed(&gc, -1, false, t) == GC_COUNTED);
    }
    assert(gc.fired == 0U);
}

static void test_window_edge(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 0U);
    (void)gesture_confirm_feed(&gc, 1, false, 10000U * MS);
    assert(gesture_confirm_feed(&gc, 1, false, 13000U * MS) == GC_FIRE);
    (void)gesture_confirm_feed(&gc, 1, false, 20000U * MS);
    assert(gesture_confirm_feed(&gc, 1, false, 23001U * MS) == GC_COUNTED);
}

static void test_other_way_restarts(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 0U);
    (void)gesture_confirm_feed(&gc, 1, false, 10000U * MS);
    assert(gesture_confirm_feed(&gc, -1, false, 10500U * MS) == GC_COUNTED);
    assert(gesture_confirm_feed(&gc, -1, false, 11000U * MS) == GC_FIRE);
    assert(gc.expired == 1U);
}

/* Old bug: a gesture seen while the head turned still counted, so the
 * head's own movement could prime the next turn.
 */
static void test_head_busy_clears_run(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 0U);
    (void)gesture_confirm_feed(&gc, 1, false, 10000U * MS);
    assert(gesture_confirm_feed(&gc, 1, true, 10500U * MS) == GC_HEAD_BUSY);
    assert(gesture_confirm_feed(&gc, 1, false, 11000U * MS) == GC_COUNTED);
    assert(gesture_confirm_feed(&gc, 1, false, 11500U * MS) == GC_FIRE);
    assert(gc.head_busy == 1U);
}

static void test_duplicate_gap(void)
{
    gesture_confirm_t gc = make(2U, 3000U, 300U);
    (void)gesture_confirm_feed(&gc, 1, false, 10000U * MS);
    assert(gesture_confirm_feed(&gc, 1, false, 10100U * MS) == GC_DUPLICATE);
    assert(gesture_confirm_feed(&gc, 1, false, 10400U * MS) == GC_FIRE);
    assert(gc.duplicates == 1U);
    /* the other way is never a duplicate */
    (void)gesture_confirm_feed(&gc, 1, false, 20000U * MS);
    assert(gesture_confirm_feed(&gc, -1, false, 20050U * MS) == GC_COUNTED);
}

static void test_count_one(void)
{
    gesture_confirm_t gc = make(1U, 3000U, 0U);
    assert(gesture_confirm_feed(&gc, 1, false, 10000U * MS) == GC_FIRE);
    assert(gesture_confirm_feed(&gc, 1, false, 10100U * MS) == GC_FIRE);
}

static void test_three(void)
{
    gesture_confirm_t gc = make(3U, 3000U, 0U);
    assert(gesture_confirm_feed(&gc, -1, false, 10000U * MS) == GC_COUNTED);
    assert(gesture_confirm_feed(&gc, -1, false, 12000U * MS) == GC_COUNTED);
    /* window counts from the previous gesture, not the first */
    assert(gesture_confirm_feed(&gc, -1, false, 14500U * MS) == GC_FIRE);
}

int main(void)
{
    test_two_same_way_fire();
    test_single_never_fires();
    test_window_edge();
    test_other_way_restarts();
    test_head_busy_clears_run();
    test_duplicate_gap();
    test_count_one();
    test_three();
    puts("test_gesture_confirm: all passed");
    return 0;
}
