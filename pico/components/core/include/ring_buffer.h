#ifndef RING_BUFFER_H
#define RING_BUFFER_H

/* Single-producer, single-consumer byte ring. The producer is an ISR and
 * the consumer is task code (or the reverse for TX). Capacity must be a
 * power of two. Overflow drops the new byte and counts it.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    uint32_t mask;
    volatile uint32_t head;      /* written by the producer only */
    volatile uint32_t tail;      /* written by the consumer only */
    volatile uint32_t overflow;  /* bytes dropped because it was full */
    volatile uint32_t high_water;
} ring_buffer_t;

/* Returns false if capacity is not a power of two (>= 2). */
bool ring_init(ring_buffer_t *ring, uint8_t *storage, uint32_t capacity);
bool ring_put(ring_buffer_t *ring, uint8_t byte);
bool ring_get(ring_buffer_t *ring, uint8_t *byte);
uint32_t ring_used(const ring_buffer_t *ring);
uint32_t ring_free(const ring_buffer_t *ring);

#endif
