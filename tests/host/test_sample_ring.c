/* Host unit test for the SPSC sample ring (runs on Linux/macOS, no ESP-IDF needed).
 *   make -C tests/host
 */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "sample_ring.h"

static void test_basic(void)
{
    sample_t storage[8];
    sample_ring_t r;
    assert(!sample_ring_init(&r, storage, 6)); /* not a power of two */
    assert(sample_ring_init(&r, storage, 8));

    sample_t in[10];
    for (int i = 0; i < 10; i++) in[i] = (sample_t){i, -i, 2 * i};

    assert(sample_ring_push(&r, in, 5) == 5);
    assert(sample_ring_count(&r) == 5);

    sample_t peek[4];
    assert(sample_ring_peek(&r, peek, 4));
    assert(peek[3].x == 3 && sample_ring_count(&r) == 5);   /* peek does not consume */
    assert(!sample_ring_peek(&r, peek, 6));

    assert(sample_ring_skip(&r, 2) == 2);
    sample_t out[8];
    assert(sample_ring_pop(&r, out, 8) == 3);
    assert(out[0].x == 2 && out[2].z == 8);

    /* Overflow accounting */
    assert(sample_ring_push(&r, in, 10) == 8);
    assert(atomic_load(&r.overflows) == 2);
    assert(sample_ring_pop(&r, out, 8) == 8);
    assert(out[7].x == 7);
    printf("test_basic OK\n");
}

#define N_TOTAL 2000000u
static sample_ring_t g_ring;

static void *producer(void *arg)
{
    (void)arg;
    sample_t burst[16];
    uint32_t next = 0;
    while (next < N_TOTAL) {
        uint32_t n = 0;
        while (n < 16 && next + n < N_TOTAL) {
            burst[n] = (sample_t){(int16_t)(next + n), 0, 0};
            n++;
        }
        uint32_t pushed = 0;
        while (pushed < n) {  /* retry instead of dropping, to check ordering */
            pushed += sample_ring_push(&g_ring, burst + pushed, n - pushed);
        }
        next += n;
    }
    return NULL;
}

static void test_threads(void)
{
    sample_t *storage = malloc(1024 * sizeof(sample_t));
    assert(sample_ring_init(&g_ring, storage, 1024));
    pthread_t th;
    pthread_create(&th, NULL, producer, NULL);

    uint32_t expected = 0;
    sample_t out[37];
    while (expected < N_TOTAL) {
        uint32_t n = sample_ring_pop(&g_ring, out, 37);
        for (uint32_t i = 0; i < n; i++) {
            if (out[i].x != (int16_t)expected) {
                fprintf(stderr, "order error at %u\n", expected);
                exit(1);
            }
            expected++;
        }
    }
    pthread_join(th, NULL);
    free(storage);
    printf("test_threads OK (%u samples in order)\n", N_TOTAL);
}

int main(void)
{
    test_basic();
    test_threads();
    printf("ALL PASSED\n");
    return 0;
}
