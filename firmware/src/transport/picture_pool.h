// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

/* One permanent pool: frame leases can end without fragmenting the heap on
 * the next stream. Callers serialize access using the existing buffer mutex. */
typedef struct {
    uint8_t* data;
    size_t capacity;
    void* context;
    uint8_t* (*allocate)(void*, size_t);
} picture_pool_t;

static inline uint8_t* picture_pool_reserve(picture_pool_t* pool, size_t size)
{
    if (!size || size > pool->capacity)
        return NULL;
    if (!pool->data)
        pool->data = pool->allocate(pool->context, pool->capacity);
    return pool->data;
}
