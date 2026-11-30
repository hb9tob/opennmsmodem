/// @file symbol_bits.c
/// @brief Reading of the bits of a symbol from a bit array.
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

#include "symbol_bits.h"

size_t opennmsmodem_take_bits(const uint8_t *tx, size_t ntx, size_t *ptr, uint32_t n) {
    size_t v = 0;
    for (uint32_t i = 0; i < n; i++) {
        v = 2 * v + (*ptr < ntx ? tx[*ptr] : 0);
        (*ptr)++;
    }
    return v;
}
