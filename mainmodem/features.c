/// @file features.c
/// @brief Run-time report of the modems selected at compile time.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include "modem_features.h"

unsigned opennmsmodem_features(void) {
    return (OPENNMSMODEM_HAVE_HF ? OPENNMSMODEM_FEATURE_HF : 0u) | (OPENNMSMODEM_HAVE_FM ? OPENNMSMODEM_FEATURE_FM : 0u);
}

const char *opennmsmodem_features_text(void) {
    static const char *const text[4] = {"", "hf", "fm", "hf,fm"};
    return text[opennmsmodem_features()];
}
