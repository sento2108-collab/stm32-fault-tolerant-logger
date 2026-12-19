/**
 * @file ring_buffer.h
 * @brief Lock-free single-producer / single-consumer byte ring buffer.
 *
 * Producer: UART RX ISR (copies new bytes out of the DMA circular buffer).
 * Consumer: CliTask.
 *
 * Why lock-free instead of a mutex/critical section: the producer is an ISR,
 * which must never block. With exactly one writer of `head` and one writer of
 * `tail`, and 16-bit indices whose loads/stores are atomic on Cortex-M3, no
 * locking is needed. Indices run freely (wrap at 65536) and are masked on
 * access, so "full" and "empty" are distinguishable without wasting a slot.
 * The capacity must be a power of two (<= 32768).
 */
#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    uint8_t *buf;
    uint16_t mask;              /* capacity - 1                        */
    volatile uint16_t head;     /* written only by the producer        */
    volatile uint16_t tail;     /* written only by the consumer        */
    volatile uint32_t overflow; /* bytes dropped because buffer full   */
} ring_buffer_t;

/** @return 0 on success, ERR_ARG if @p capacity is not a power of two. */
int rb_init(ring_buffer_t *rb, uint8_t *storage, size_t capacity);

/** Producer side. @return number of bytes stored (rest counted as overflow). */
size_t rb_write(ring_buffer_t *rb, const uint8_t *data, size_t len);

/** Consumer side. @return number of bytes copied into @p out. */
size_t rb_read(ring_buffer_t *rb, uint8_t *out, size_t max);

size_t rb_count(const ring_buffer_t *rb);
size_t rb_free(const ring_buffer_t *rb);

/** Consumer side only: discard everything currently stored. */
void rb_flush(ring_buffer_t *rb);

#endif /* RING_BUFFER_H */
