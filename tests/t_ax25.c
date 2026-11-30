/// @file t_ax25.c
/// @brief t_ax25: the VARA compact encoding of AX.25 frames, round trip. Control and PID bytes above 0x7F survive, and the
///        command/response bits of the two addresses are the only bits the encoding does not carry.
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

#include <stdio.h>
#include <string.h>

#include "ax25.h"
#include "mem.h"

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

// Writes one address into f: the call sign padded with spaces to 6 characters, each shifted left by one bit as in AX.25, and
// the given SSID byte (which carries the command/response bit). Returns the 7 bytes written.
static size_t put_addr(uint8_t *f, const char *call, uint8_t ssid_byte) {
    size_t n = 0;
    for (size_t i = 0; i < 6; i++)
        f[n++] = (uint8_t) ((i < strlen(call) ? (uint8_t) call[i] : ' ') << 1);
    f[n++] = ssid_byte;
    return n;
}

// Builds a UI-style frame into f: destination address, source address, control byte, PID and info bytes. The SSID bytes of
// the two addresses are given whole, including their command/response bits. Returns the frame length.
static size_t build(uint8_t *f, const char *dest, uint8_t dest_ssid, const char *src, uint8_t src_ssid, uint8_t ctrl, uint8_t pid, const uint8_t *info,
                    size_t info_n) {
    size_t n = put_addr(f, dest, dest_ssid);
    n += put_addr(f + n, src, src_ssid);
    f[n++] = ctrl;
    f[n++] = pid;
    if (info_n > 0)
        memcpy(f + n, info, info_n);
    return n + info_n;
}

// Round trip of one frame through the encoding. The command/response bits of the destination and source are not
// carried, so both frames are compared with those bits cleared. Every other bit must come back.
static void round_trip(const char *name, const uint8_t *frame, size_t n) {
    opennmsmodem_bytes enc = {0};
    opennmsmodem_ax25_err e = opennmsmodem_ax25_encode(frame, n, OPENNMSMODEM_KISS_AX25, &enc, NULL);
    CHECK(e == OPENNMSMODEM_AX25_OK);
    opennmsmodem_kiss_cmd cmd = OPENNMSMODEM_KISS_AX25_LONG;
    opennmsmodem_bytes dec = {0};
    CHECK(opennmsmodem_ax25_decode(enc.v, enc.n, &cmd, &dec));
    CHECK(cmd == OPENNMSMODEM_KISS_AX25);
    CHECK(dec.n == n);
    if (dec.n == n) {
        uint8_t a[300], b[300];
        memcpy(a, frame, n);
        memcpy(b, dec.v, n);
        a[6] &= 0x7F;
        a[13] &= 0x7F;
        b[6] &= 0x7F;
        b[13] &= 0x7F;
        if (memcmp(a, b, n) != 0)
            printf("%s: sent and received differ beyond the C bits\n", name);
        CHECK(memcmp(a, b, n) == 0);
        if (!(frame[6] & 0x80))
            CHECK(frame[6] == dec.v[6]); // a response: its destination bits come back exact
    }
    if (dec.v)
        opennmsmodem_vec_free(&dec);
    if (enc.v)
        opennmsmodem_vec_free(&enc);
}

int main(void) {
    mm_mem_install();
    uint8_t f[300];
    size_t n;
    const uint8_t text[] = "NET/ROM";
    const uint8_t bin[] = {0x01, 0xC0, 0xFE, 0x7F, 0x80, 0xFF};

    n = build(f, "APZXIT", 0xE0, "TEST5", 0x61, 0x03, 0xF0, NULL, 0);
    round_trip("UI empty info", f, n);

    n = build(f, "APZXIT", 0xE0, "TEST5", 0x61, 0x03, 0xCF, text, sizeof text - 1);
    round_trip("PID CF", f, n);

    n = build(f, "TEST5", 0xFE, "V2X", 0x61, 0x03, 0xF0, (const uint8_t *) "hello", 5);
    round_trip("SSID 15, C set", f, n);

    n = build(f, "TEST5", 0x60, "V2X", 0x61, 0x03, 0xCF, text, sizeof text - 1);
    round_trip("response, C clear", f, n);

    n = build(f, "APZXIT", 0xE0, "TEST5", 0x61, 0x03, 0xF0, bin, sizeof bin);
    round_trip("binary info", f, n);

    // UI frames with PID F0 keep their text encoding: the PID byte is implicit and does not make the frame binary.
    n = build(f, "CQ", 0xE0, "TEST5", 0x61, 0x03, 0xF0, text, sizeof text - 1);
    opennmsmodem_ax25_rec rec;
    CHECK(opennmsmodem_ax25_parse(f, n, OPENNMSMODEM_KISS_AX25, &rec) == OPENNMSMODEM_AX25_OK);
    CHECK(rec.aprs_type == OPENNMSMODEM_APRS_TEXT);
    round_trip("UI text, PID F0", f, n);

    printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
