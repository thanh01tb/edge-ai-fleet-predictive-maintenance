#pragma once
/*
 * Lock-free single-producer / single-consumer ring buffer of 3-axis samples.
 *
 * Producer: sensor_task (pushes FIFO bursts).
 * Consumer: dsp_task later; stream_task in week 1.
 *
 * Pure C (no ESP-IDF dependency) so it can be unit-tested on the host.
 * The caller supplies the storage, e.g. heap_caps_malloc(..., MALLOC_CAP_SPIRAM).
 */
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} sample_t;

typedef struct {
    sample_t *buf;
    uint32_t capacity;           /* power of two */
    uint32_t mask;
    _Atomic uint32_t head;       /* written only by producer */
    _Atomic uint32_t tail;       /* written only by consumer */
    _Atomic uint32_t overflows;  /* samples dropped because the ring was full */
} sample_ring_t;

/* capacity must be a power of two. Returns false otherwise. */
bool sample_ring_init(sample_ring_t *r, sample_t *storage, uint32_t capacity);

/* Number of samples available to read. */
uint32_t sample_ring_count(const sample_ring_t *r);

/* Push up to n samples; extra samples are dropped and counted in overflows. Returns pushed. */
uint32_t sample_ring_push(sample_ring_t *r, const sample_t *src, uint32_t n);

/* Pop up to n samples into dst. Returns popped. */
uint32_t sample_ring_pop(sample_ring_t *r, sample_t *dst, uint32_t n);

/* Copy n samples starting at the read position without consuming (for overlapping windows). */
bool sample_ring_peek(const sample_ring_t *r, sample_t *dst, uint32_t n);

/* Consume n samples without copying (e.g. hop of 512 after a 1024 window). */
uint32_t sample_ring_skip(sample_ring_t *r, uint32_t n);

#ifdef __cplusplus
}
#endif
