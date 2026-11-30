/// @file call.c
/// @brief Call sign hashing, SSID codes and the 6-byte packed call sign of VARA frames.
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

#include "call.h"
#include "crc.h"

#include <ctype.h>

uint32_t opennmsmodem_call_hash(const uint8_t *call, size_t n) {
    if (n == 0)
        return 0;
    uint32_t c1 = opennmsmodem_crc16_genibus(call, n);
    size_t k = n >= 3 ? n - 3 : 0;
    uint32_t c2 = opennmsmodem_crc16_genibus(call + k, n - k);
    return ((c2 >> 8) << 16) | c1;
}

uint32_t opennmsmodem_call_hash_str(const char *call) {
    return opennmsmodem_call_hash((const uint8_t *) call, strlen(call));
}

bool opennmsmodem_ssid_code(const char *ssid, size_t n, uint8_t *out) {
    if (n == 1 && ssid[0] == 'T') {
        *out = 0x10;
        return true;
    }
    if (n == 1 && ssid[0] == 'R') {
        *out = 0x11;
        return true;
    }
    if (n == 1 && ssid[0] == 'X') {
        *out = 0x12;
        return true;
    }
    if (n == 1 && ssid[0] == 'L') {
        *out = 0x13;
        return true;
    }
    size_t i = 0;
    if (n > 0 && ssid[0] == '+')
        i = 1;
    if (i == n)
        return false;
    unsigned v = 0;
    for (; i < n; i++) {
        if (ssid[i] < '0' || ssid[i] > '9')
            return false;
        v = v * 10 + (unsigned) (ssid[i] - '0');
        if (v > 255)
            return false;
    }
    *out = (uint8_t) v;
    return true;
}

void opennmsmodem_with_ssid(const char *base, uint8_t code, char *out) {
    switch (code) {
        case 0:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s", base);
            break;
        case 0x10:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-T", base);
            break;
        case 0x11:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-R", base);
            break;
        case 0x12:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-X", base);
            break;
        case 0x13:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-L", base);
            break;
        default:
            snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-%u", base, (unsigned) code);
            break;
    }
}

void opennmsmodem_call_canonical(const char *call, char *out) {
    char t[OPENNMSMODEM_CALL_MAX];
    snprintf(t, sizeof t, "%s", call);
    char *dash = strchr(t, '-');
    uint8_t code;
    if (dash && dash[1] >= '0' && dash[1] <= '9' && opennmsmodem_ssid_code(dash + 1, strlen(dash + 1), &code) && code >= 1 && code <= 0x13) {
        *dash = 0;
        opennmsmodem_with_ssid(t, code, out);
        return;
    }
    snprintf(out, OPENNMSMODEM_CALL_MAX, "%s", t);
}

bool opennmsmodem_call_same(const char *a, const char *b) {
    if (!a[0] || !b[0])
        return false;
    char ca[OPENNMSMODEM_CALL_MAX], cb[OPENNMSMODEM_CALL_MAX];
    opennmsmodem_call_canonical(a, ca);
    opennmsmodem_call_canonical(b, cb);
    for (size_t i = 0;; i++) {
        if (toupper((unsigned char) ca[i]) != toupper((unsigned char) cb[i]))
            return false;
        if (!ca[i])
            return true;
    }
}

bool opennmsmodem_call_alternate(const char *call, char *out) {
    out[0] = 0;
    const char *dash = strchr(call, '-');
    if (!dash)
        return false;
    size_t bl = (size_t) (dash - call);
    char base[8];
    if (bl == 0 || bl >= sizeof base)
        return false;
    memcpy(base, call, bl);
    base[bl] = 0;
    const char *sfx = dash + 1;
    size_t sl = strlen(sfx);
    uint8_t code;
    if (!opennmsmodem_ssid_code(sfx, sl, &code) || code < 1 || code > 0x13 || (code > 9 && code < 0x10))
        return false;
    bool canonical = sl == 1;
    if (!canonical)
        opennmsmodem_with_ssid(base, code, out);
    else if (code <= 9)
        snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-0%u", base, (unsigned) code);
    else
        snprintf(out, OPENNMSMODEM_CALL_MAX, "%s-%u", base, (unsigned) code);
    return true;
}

void opennmsmodem_pack_call(const uint8_t *call, size_t n, uint8_t out[6]) {
    size_t base_len = n;
    uint8_t ssid = 0;
    for (size_t i = 0; i < n; i++) {
        if (call[i] == '-') {
            base_len = i;
            uint8_t code;
            if (opennmsmodem_ssid_code((const char *) call + i + 1, n - i - 1, &code) && code >= 1 && code <= 0x13)
                ssid = code;
            break;
        }
    }
    uint8_t codes[8] = {0};
    size_t m = 0;
    for (size_t i = 0; i < base_len && m < 8; i++) {
        uint8_t c = call[i];
        if (c >= 'A' && c <= 'Z')
            codes[m++] = (uint8_t) (c - 'A' + 1);
        else if (c >= '0' && c <= '9')
            codes[m++] = (uint8_t) (c - '0' + 27);
        else
            codes[m++] = 0;
    }
    size_t len = base_len > 7 ? base_len : 7;
    if (len < 8)
        codes[len] = ssid;
    uint64_t bits = 0;
    for (int i = 0; i < 8; i++)
        bits = (bits << 6) | (uint64_t) (codes[i] & 63);
    for (int i = 0; i < 6; i++)
        out[i] = (uint8_t) (bits >> (8 * (5 - i)));
}

void opennmsmodem_unpack_call(const uint8_t b[6], char *out) {
    uint64_t v = 0;
    for (int i = 0; i < 6; i++)
        v = (v << 8) | b[i];
    char base[8];
    int k = 0;
    for (int i = 7; i >= 1; i--) {
        unsigned c = (unsigned) ((v >> (6 * i)) & 63);
        if (c >= 1 && c <= 26)
            base[k++] = (char) ('A' + c - 1);
        else if (c >= 27 && c <= 36)
            base[k++] = (char) ('0' + c - 27);
        else
            base[k++] = ' ';
    }
    base[k] = 0;
    while (k > 0 && base[k - 1] == ' ')
        base[--k] = 0;
    opennmsmodem_with_ssid(base, (uint8_t) (v & 0x1f), out);
}

bool opennmsmodem_is_us_call(const char *call) {
    size_t n = 0;
    while (call[n] && call[n] != '-')
        n++;
    const char *base = call;
    if (n < 4 || n > 6)
        return false;
    if (!strchr("NKWA", base[0]) || base[0] == 0)
        return false;
    size_t digits = 0, pos = 0;
    for (size_t i = 0; i < n; i++) {
        if (isdigit((unsigned char) base[i])) {
            if (digits == 0)
                pos = i;
            digits++;
        }
    }
    if (digits != 1 || pos < 1 || pos > 2)
        return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char) base[i]) || (unsigned char) base[i] > 127)
            return false;
    if (base[0] == 'A' && base[1] >= 'M' && base[1] <= 'Z')
        return false;
    size_t pre = pos, suf = n - pos - 1;
    if (pre == 2 && suf == 3)
        return base[0] == 'K' || base[0] == 'W';
    if (pre == 2 && suf == 2 && base[0] == 'A')
        return base[1] >= 'A' && base[1] <= 'L';
    return true;
}
