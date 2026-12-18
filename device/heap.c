/* The engine allocates only at init. The FM-1 has no malloc of its own
 * unless Bluetooth's shim is linked, and .bss is 96 KB, so the block
 * lives in the pool. free rewinds the last block, which is how shutdown
 * walks the buffers back. */
#ifndef PLAT_HOST

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Eight modulated room lines, six diffusers and both 500 ms delays.
 * Reserve 18 KiB more of the pool than the four-line room used. */
#define HEAP_BYTES 261120u

static __attribute__((section(".pool"))) uint8_t heap[HEAP_BYTES];
static uint32_t used;

void *malloc(size_t n)
{
    uint32_t bytes, next;
    bytes = ((uint32_t)n + 7u) & ~7u;
    next = (used + 4u + bytes + 7u) & ~7u;
    if (next < used || next > HEAP_BYTES)
        return 0;
    *(uint32_t *)(heap + used) = bytes;
    used = next;
    return heap + (next - bytes);
}

void *calloc(size_t count, size_t size)
{
    size_t n = count * size;
    void *p = malloc(n);
    if (p)
        memset(p, 0, n);
    return p;
}

void free(void *p)
{
    (void)p; /* one init. The engine frees on shutdown, which this image does not call. */
}

#endif
