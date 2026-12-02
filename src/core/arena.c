#include "dqix3ds/arena.h"

#include <string.h>

static bool dq_is_pow2(size_t value) {
    return value != 0 && (value & (value - 1)) == 0;
}

void dq_arena_init(dq_arena *arena, void *base, size_t capacity) {
    if (!arena) {
        return;
    }
    memset(arena, 0, sizeof *arena);
    arena->base = (uint8_t *)base;
    arena->capacity = base ? capacity : 0;
}

void *dq_arena_alloc(dq_arena *arena, size_t size, size_t alignment) {
    if (!arena || !arena->base || size == 0) {
        return NULL;
    }
    if (!dq_is_pow2(alignment)) {
        arena->fail_count++;
        return NULL;
    }

    const uintptr_t start = (uintptr_t)arena->base + (uintptr_t)arena->offset;
    const uintptr_t aligned = (start + (uintptr_t)alignment - 1u) &
                              ~((uintptr_t)alignment - 1u);
    const size_t pad = (size_t)(aligned - start);

    if (pad > arena->capacity - arena->offset) {
        arena->fail_count++;
        return NULL;
    }
    const size_t available = arena->capacity - arena->offset - pad;
    if (size > available) {
        arena->fail_count++;
        return NULL;
    }

    arena->offset += pad + size;
    if (arena->offset > arena->high_water) {
        arena->high_water = arena->offset;
    }
    arena->alloc_count++;
    return (void *)aligned;
}

void *dq_arena_calloc(dq_arena *arena, size_t count, size_t size, size_t alignment) {
    if (count != 0 && size > SIZE_MAX / count) {
        if (arena) {
            arena->fail_count++;
        }
        return NULL;
    }
    const size_t bytes = count * size;
    void *p = dq_arena_alloc(arena, bytes, alignment);
    if (p) {
        memset(p, 0, bytes);
    }
    return p;
}

size_t dq_arena_mark(const dq_arena *arena) {
    return arena ? arena->offset : 0;
}

bool dq_arena_rewind(dq_arena *arena, size_t mark) {
    if (!arena || mark > arena->offset) {
        return false;
    }
    arena->offset = mark;
    return true;
}

void dq_arena_reset(dq_arena *arena) {
    if (!arena) {
        return;
    }
    arena->offset = 0;
    arena->high_water = 0;
    arena->alloc_count = 0;
    arena->fail_count = 0;
}

size_t dq_arena_used(const dq_arena *arena) {
    return arena ? arena->offset : 0;
}

size_t dq_arena_remaining(const dq_arena *arena) {
    return arena ? arena->capacity - arena->offset : 0;
}

size_t dq_arena_high_water(const dq_arena *arena) {
    return arena ? arena->high_water : 0;
}
