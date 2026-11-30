/// @file mem.c
/// @brief Memory provider of the opennmsmodem program: the allocator that the libraries use, backed by the C library heap.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.
///
/// @par Origin
/// Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
/// credited here out of respect for the original author.

#include "mem.h"

#include <stdlib.h>

#include "opennmsmodem_common.h"

static void *mm_alloc(void *ctx, size_t n) {
    (void) ctx;
    return malloc(n);
}

static void *mm_zalloc(void *ctx, size_t count, size_t size) {
    (void) ctx;
    return calloc(count, size);
}

static void *mm_resize(void *ctx, void *p, size_t n) {
    (void) ctx;
    return realloc(p, n);
}

static void mm_release(void *ctx, void *p) {
    (void) ctx;
    free(p);
}

void mm_mem_install(void) {
    static const opennmsmodem_allocator provider = {NULL, mm_alloc, mm_zalloc, mm_resize, mm_release};
    opennmsmodem_allocator_install(&provider);
}
