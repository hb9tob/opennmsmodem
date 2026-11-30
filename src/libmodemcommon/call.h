/**
 * @file call.h
 * @brief Call sign hashing, SSID codes and the 6-byte packed call sign of VARA frames.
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

#ifndef LIBMODEMCOMMON_CALL_H
#define LIBMODEMCOMMON_CALL_H

#include "opennmsmodem_common.h"

/** @brief Size of a buffer able to hold any unpacked call sign with its SSID and the terminating NUL. */
#define OPENNMSMODEM_CALL_MAX 24

/**
 * @brief 24-bit hash of a call sign: CRC of the whole call plus the high byte of the CRC of its last three characters.
 * @param call Call sign bytes.
 * @param n Length (0 gives hash 0).
 * @return Hash in the low 24 bits.
 */
uint32_t opennmsmodem_call_hash(const uint8_t *call, size_t n);

/**
 * @brief Hash of a NUL-terminated call sign.
 * @param call Call sign.
 * @return Hash in the low 24 bits.
 */
uint32_t opennmsmodem_call_hash_str(const char *call);

/**
 * @brief Code of an SSID suffix: digits as numbers, T/R/X/L as 0x10..0x13.
 * @param ssid Suffix text (without the dash).
 * @param n Length of the suffix.
 * @param out Receives the code.
 * @return True when the suffix is valid.
 */
bool opennmsmodem_ssid_code(const char *ssid, size_t n, uint8_t *out);

/**
 * @brief Appends the SSID suffix for a code to a base call.
 * @param base Base call sign.
 * @param code SSID code (0 = none, 0x10..0x13 = T/R/X/L, otherwise a number).
 * @param out Output buffer of at least OPENNMSMODEM_CALL_MAX bytes.
 */
void opennmsmodem_with_ssid(const char *base, uint8_t code, char *out);

/**
 * @brief Canonical text of a call sign: the text that opennmsmodem_unpack_call() gives back for its packed form.
 *
 * The packed form keeps the SSID as a code, so several spellings share one code: a two-digit SSID with a leading
 * zero ("-01" .. "-09") is the number without the zero ("-1" .. "-9"), and the numbers 16 .. 19 are the codes of the
 * letter suffixes ("-16" is "-T", "-17" is "-R", "-18" is "-X", "-19" is "-L"). Any other text is copied unchanged.
 *
 * Hashes, codebooks and frame markers are computed from the call text. VARA hashes its own calls (the MYCALL list and
 * the target of a CONNECT) as they were spelled by the host, and the call of the other station as it unpacks it from
 * the air, which is this canonical form. opennmsmodem does the same: the calls of the MYCALL list and the target of a
 * CONNECT keep their spelling, the own call of a caller and every call taken from the air use this form.
 *
 * @param call Call sign (NUL-terminated, may contain -SSID).
 * @param out Output buffer of at least OPENNMSMODEM_CALL_MAX bytes; may be the same buffer as call.
 */
void opennmsmodem_call_canonical(const char *call, char *out);

/**
 * @brief Tells whether two call signs are the same station: equal canonical forms (opennmsmodem_call_canonical()), letters
 *        compared without regard to case.
 * @param a First call sign.
 * @param b Second call sign.
 * @return True when both name the same call and SSID code; false when either one is empty.
 */
bool opennmsmodem_call_same(const char *a, const char *b);

/**
 * @brief The other spelling of a call sign whose SSID code has two: "-1" .. "-9" and "-01" .. "-09", "-T" .. "-L" and
 *        "-16" .. "-19".
 *
 * A station that unpacks such a call from the air sees only the code, while the peer hashes the call as its host
 * spelled it. The answering side of a link uses this function to try the second spelling when the peer does not take
 * its replies.
 *
 * @param call Call sign (NUL-terminated, may contain -SSID).
 * @param out Output buffer of at least OPENNMSMODEM_CALL_MAX bytes (must not be the same buffer as call).
 * @return True when the call has a second spelling, written to out; false otherwise (out is then an empty string).
 */
bool opennmsmodem_call_alternate(const char *call, char *out);

/**
 * @brief Packs a call sign into the 48-bit VARA form: eight 6-bit codes, the last one the SSID.
 * @param call Call sign bytes (may contain -SSID).
 * @param n Length of the call sign.
 * @param out Six output bytes.
 */
void opennmsmodem_pack_call(const uint8_t *call, size_t n, uint8_t out[6]);

/**
 * @brief Unpacks a 48-bit packed call sign.
 * @param b Six packed bytes.
 * @param out Output buffer of at least OPENNMSMODEM_CALL_MAX bytes.
 */
void opennmsmodem_unpack_call(const uint8_t b[6], char *out);

/**
 * @brief Tells whether a call sign is a valid United States amateur call (used to force CW identification).
 * @param call Call sign (an -SSID suffix is ignored).
 * @return True for a US call.
 */
bool opennmsmodem_is_us_call(const char *call);

#endif // LIBMODEMCOMMON_CALL_H
