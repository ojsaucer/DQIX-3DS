/* Bounded bump allocator: all runtime allocations are explicit and measurable.
 *
 * Rationale (HARDWARE_CONSTRAINTS.md): CTR application memory is small and a
 * fragmented newlib heap is the enemy of a stable frame cadence. Long-lived
 * data goes in arenas with a known budget; the high-water mark is reported by
 * the benchmark packet so memory regressions are visible, not guessed.
 */
#ifndef DQIX3DS_ARENA_H
#define DQIX3DS_ARENA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct dq_arena {
    uint8_t *base;
    size_t capacity;
    size_t offset;
    size_t high_water;   /* peak offset since last reset */
    uint32_t alloc_count;
    uint32_t fail_count; /* allocation attempts that did not fit */
} dq_arena;

/* base must be at least 8-byte aligned; capacity may be 0 (all allocations fail). */
void dq_arena_init(dq_arena *arena, void *base, size_t capacity);

/* Returns NULL when the request does not fit or alignment is not a power of two.
 * A failed request never moves the offset. */
void *dq_arena_alloc(dq_arena *arena, size_t size, size_t alignment);

/* Zero-filled allocation. Returns NULL on overflow or exhaustion. */
void *dq_arena_calloc(dq_arena *arena, size_t count, size_t size, size_t alignment);

/* Mark/rewind implements frame or scene scopes without freeing individual blocks. */
size_t dq_arena_mark(const dq_arena *arena);
bool dq_arena_rewind(dq_arena *arena, size_t mark);

void dq_arena_reset(dq_arena *arena);

size_t dq_arena_used(const dq_arena *arena);
size_t dq_arena_remaining(const dq_arena *arena);
size_t dq_arena_high_water(const dq_arena *arena);

#endif /* DQIX3DS_ARENA_H */
