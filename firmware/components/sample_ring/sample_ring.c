#include "sample_ring.h"

bool sample_ring_init(sample_ring_t *r, sample_t *storage, uint32_t capacity)
{
    if (r == NULL || storage == NULL || capacity == 0 || (capacity & (capacity - 1)) != 0) {
        return false;
    }
    r->buf = storage;
    r->capacity = capacity;
    r->mask = capacity - 1;
    atomic_store(&r->head, 0);
    atomic_store(&r->tail, 0);
    atomic_store(&r->overflows, 0);
    return true;
}

uint32_t sample_ring_count(const sample_ring_t *r)
{
    uint32_t head = atomic_load_explicit(&((sample_ring_t *)r)->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&((sample_ring_t *)r)->tail, memory_order_acquire);
    return head - tail; /* unsigned wrap-around is intended */
}

uint32_t sample_ring_push(sample_ring_t *r, const sample_t *src, uint32_t n)
{
    uint32_t head = atomic_load_explicit(&r->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_acquire);
    uint32_t free_slots = r->capacity - (head - tail);
    uint32_t todo = n < free_slots ? n : free_slots;

    for (uint32_t i = 0; i < todo; i++) {
        r->buf[(head + i) & r->mask] = src[i];
    }
    atomic_store_explicit(&r->head, head + todo, memory_order_release);

    if (todo < n) {
        atomic_fetch_add_explicit(&r->overflows, n - todo, memory_order_relaxed);
    }
    return todo;
}

bool sample_ring_peek(const sample_ring_t *r, sample_t *dst, uint32_t n)
{
    uint32_t tail = atomic_load_explicit(&((sample_ring_t *)r)->tail, memory_order_relaxed);
    if (sample_ring_count(r) < n) {
        return false;
    }
    for (uint32_t i = 0; i < n; i++) {
        dst[i] = r->buf[(tail + i) & r->mask];
    }
    return true;
}

uint32_t sample_ring_skip(sample_ring_t *r, uint32_t n)
{
    uint32_t avail = sample_ring_count(r);
    uint32_t todo = n < avail ? n : avail;
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed);
    atomic_store_explicit(&r->tail, tail + todo, memory_order_release);
    return todo;
}

uint32_t sample_ring_pop(sample_ring_t *r, sample_t *dst, uint32_t n)
{
    uint32_t avail = sample_ring_count(r);
    uint32_t todo = n < avail ? n : avail;
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed);
    for (uint32_t i = 0; i < todo; i++) {
        dst[i] = r->buf[(tail + i) & r->mask];
    }
    atomic_store_explicit(&r->tail, tail + todo, memory_order_release);
    return todo;
}
