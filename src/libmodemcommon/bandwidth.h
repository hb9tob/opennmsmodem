/**
 * @file bandwidth.h
 * @brief Bandwidth settings of the HF and FM modes, shared by every library because link events, the host interface and the
 *        calls of the program carry them.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 *
 * @par Origin
 * Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
 * credited here out of respect for the original author.
 */

#ifndef LIBMODEMCOMMON_BANDWIDTH_H
#define LIBMODEMCOMMON_BANDWIDTH_H

/** @brief HF bandwidth setting. */
typedef enum {
    OPENNMSMODEM_BW500 = 0,  ///< 500 Hz mode.
    OPENNMSMODEM_BW2300 = 1, ///< 2300 Hz mode.
    OPENNMSMODEM_BW2750 = 2, ///< 2750 Hz mode.
} opennmsmodem_bw;

/** @brief FM bandwidth setting. */
typedef enum {
    OPENNMSMODEM_FM_NARROW = 0, ///< Narrow mode.
    OPENNMSMODEM_FM_WIDE = 1,   ///< Wide mode.
} opennmsmodem_fmbw;

#endif // LIBMODEMCOMMON_BANDWIDTH_H
