/**
 * @file ring_buffer.c
 */
#include "ring_buffer.h"
#include "common.h"

/* Compiler barrier: data must be written before the index that publishes it.
 * Cortex-M3 is single-core and does not reorder normal memory accesses as seen
 * by an ISR on the same core, so a compiler barrier is sufficient here.      */
#define RB_BARRIER() __asm__ volatile("" ::: "memory")

int rb_init(ring_buffer_t *rb, uint8_t *storage, size_t capacity)
{
    if (rb == NULL || storage == NULL || capacity < 2u || capacity > 32768u ||
        (capacity & (capacity - 1u)) != 0u) {
        return ERR_ARG;
    }
    rb->buf = storage;
    rb->mask = (uint16_t)(capacity - 1u);
    rb->head = 0;
    rb->tail = 0;
    rb->overflow = 0;
    return ERR_OK;
}

size_t rb_count(const ring_buffer_t *rb)
{
    return (uint16_t)(rb->head - rb->tail);
}

size_t rb_free(const ring_buffer_t *rb)
{
    return (size_t)rb->mask + 1u - rb_count(rb);
}

size_t rb_write(ring_buffer_t *rb, const uint8_t *data, size_t len)
{
    uint16_t head = rb->head;
    size_t space = rb_free(rb);
    size_t n = (len < space) ? len : space;

    for (size_t i = 0; i < n; i++) {
        rb->buf[(uint16_t)(head + i) & rb->mask] = data[i];
    }
    RB_BARRIER();
    rb->head = (uint16_t)(head + n);
    rb->overflow += (uint32_t)(len - n);
    return n;
}

size_t rb_read(ring_buffer_t *rb, uint8_t *out, size_t max)
{
    uint16_t tail = rb->tail;
    size_t avail = rb_count(rb);
    size_t n = (max < avail) ? max : avail;

    for (size_t i = 0; i < n; i++) {
        out[i] = rb->buf[(uint16_t)(tail + i) & rb->mask];
    }
    RB_BARRIER();
    rb->tail = (uint16_t)(tail + n);
    return n;
}

void rb_flush(ring_buffer_t *rb)
{
    rb->tail = rb->head;
}
