/**
 * @file fm_kiss.h
 * @brief KISS unproto limits of the FM modem.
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

#ifndef LIBMODEMFM_FM_KISS_H
#define LIBMODEMFM_FM_KISS_H

#define OPENNMSMODEM_KISS_FM_MAX_FRAGMENTS 10 ///< Most fragments of an FM unproto buffer.
#define OPENNMSMODEM_KISS_FM_CRC_MASK 0xF8    ///< CRC bits carried by FM fragments.

#endif // LIBMODEMFM_FM_KISS_H
