#include "ring_buffer.h"

bool ring_init(ring_buffer_t *ring, uint8_t *storage, uint32_t capacity)
{
    if ((ring == NULL) || (storage == NULL) || (capacity < 2U)
        || ((capacity & (capacity - 1U)) != 0U)) {
        return false;
    }
    ring->data = storage;
    ring->mask = capacity - 1U;
    ring->head = 0U;
    ring->tail = 0U;
    ring->overflow = 0U;
    ring->high_water = 0U;
    return true;
}

uint32_t ring_used(const ring_buffer_t *ring)
{
    /* Unsigned wrap-around keeps this correct after 2^32 bytes. */
    return ring->head - ring->tail;
}

uint32_t ring_free(const ring_buffer_t *ring)
{
    return (ring->mask + 1U) - ring_used(ring);
}

bool ring_put(ring_buffer_t *ring, uint8_t byte)
{
    uint32_t head = ring->head;
    uint32_t used = head - ring->tail;

    if (used > ring->mask) {
        ++ring->overflow;
        return false;
    }
    ring->data[head & ring->mask] = byte;
    /* The data write must land before the consumer sees the new head. */
    __asm volatile("" ::: "memory");
    ring->head = head + 1U;
    if ((used + 1U) > ring->high_water) {
        ring->high_water = used + 1U;
    }
    return true;
}

bool ring_get(ring_buffer_t *ring, uint8_t *byte)
{
    uint32_t tail = ring->tail;

    if (ring->head == tail) {
        return false;
    }
    *byte = ring->data[tail & ring->mask];
    __asm volatile("" ::: "memory");
    ring->tail = tail + 1U;
    return true;
}
