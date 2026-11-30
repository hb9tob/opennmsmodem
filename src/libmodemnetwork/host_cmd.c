/// @file host_cmd.c
/// @brief VARA host command parser and response text helpers.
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

#include <ctype.h>
#include <errno.h>

#include "host.h"

static bool fix_suffix(const char *t, char *out, size_t cap) {
    size_t n = strlen(t);
    if (n == 8 && !strchr(t, '-') && strchr("RTXL", t[7]) && t[7]) {
        snprintf(out, cap, "%.7s-%c", t, t[7]);
        return true;
    }
    snprintf(out, cap, "%s", t);
    return n < cap;
}

bool opennmsmodem_valid_call(const char *t, char *out) {
    char u[OPENNMSMODEM_CALL_MAX];
    size_t n = strlen(t);
    if (n >= sizeof u)
        return false;
    for (size_t i = 0; i <= n; i++)
        u[i] = (char) toupper((unsigned char) t[i]);
    const char *dash = strchr(u, '-');
    size_t bl = dash ? (size_t) (dash - u) : n;
    if (bl < 1 || bl > 7)
        return false;
    for (size_t i = 0; i < bl; i++)
        if (!((u[i] >= 'A' && u[i] <= 'Z') || (u[i] >= '0' && u[i] <= '9')))
            return false;
    if (dash) {
        const char *s = dash + 1;
        size_t sl = strlen(s);
        bool ok = false;
        if (sl == 1)
            ok = strchr("TRXL", s[0]) || (s[0] >= '1' && s[0] <= '9');
        else if (sl == 2 && isdigit((unsigned char) s[0]) && isdigit((unsigned char) s[1])) {
            int v = (s[0] - '0') * 10 + (s[1] - '0');
            ok = v >= 1 && v <= 19;
        }
        if (!ok)
            return false;
    }
    memcpy(out, u, n + 1);
    return true;
}

// A call as the host spelled it (upper case), for the MYCALL list and the target of a CONNECT.
static bool call(const char *t, char *out) {
    char f[OPENNMSMODEM_CALL_MAX + 2];
    if (!fix_suffix(t, f, sizeof f))
        return false;
    return opennmsmodem_valid_call(f, out);
}

// A call in the form it has on the air, for the own call of a CONNECT and the digipeaters of a route.
static bool canonical_call(const char *t, char *out) {
    if (!call(t, out))
        return false;
    opennmsmodem_call_canonical(out, out);
    return true;
}

// The call of a CQFRAME: VARA HF 4.9.1 and VARA FM 4.4.1 take every call the host parser takes, an SSID of one character
// (1 .. 9, T, R, X, L), a leading zero ("-01") or a number 10 .. 19. The SSID field of the frame holds 0 .. 15 and is
// filled by opennmsmodem_station_cq_frame().
static bool cq_call(const char *t, char *out) {
    return call(t, out);
}

static bool vb_radix(const char *s, int radix, size_t shrt, double *out) {
    size_t n = 0;
    uint64_t v = 0;
    while (s[n]) {
        int c = toupper((unsigned char) s[n]);
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
        if (d >= radix)
            break;
        v = v * (uint64_t) radix + (uint64_t) d;
        if (v > UINT32_MAX)
            return false;
        n++;
    }
    if (n == 0)
        return false;
    uint32_t u = (uint32_t) v;
    *out = n <= shrt && u <= 0xffff ? (double) (int16_t) (uint16_t) u : (double) (int32_t) u;
    return true;
}

static bool vb_num(const char *in, double *out) {
    char s[OPENNMSMODEM_HOST_MAX_LINE + 1];
    size_t k = 0;
    for (size_t i = 0; in[i] && k < OPENNMSMODEM_HOST_MAX_LINE; i++) {
        unsigned char c = (unsigned char) in[i];
        if (c == '\t' || c == '\n' || c == '\r' || c == ' ')
            continue;
        if (c == 0xE3 && (unsigned char) in[i + 1] == 0x80 && (unsigned char) in[i + 2] == 0x80) {
            i += 2;
            continue;
        }
        s[k++] = (char) c;
    }
    s[k] = 0;
    if ((s[0] == '&') && (s[1] == 'H' || s[1] == 'h'))
        return vb_radix(s + 2, 16, 4, out);
    if ((s[0] == '&') && (s[1] == 'O' || s[1] == 'o'))
        return vb_radix(s + 2, 8, 6, out);
    size_t i = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    size_t int_ = 0, frac = 0;
    while (isdigit((unsigned char) s[i + int_]))
        int_++;
    i += int_;
    if (s[i] == '.') {
        while (isdigit((unsigned char) s[i + 1 + frac]))
            frac++;
        i += 1 + frac;
    }
    if (int_ + frac == 0)
        return false;
    char buf[OPENNMSMODEM_HOST_MAX_LINE + 2];
    if (s[i] == 'D' || s[i] == 'd' || s[i] == 'E' || s[i] == 'e') {
        size_t j = i + 1 + ((s[i + 1] == '-' || s[i + 1] == '+') ? 1 : 0);
        size_t n = 0;
        while (isdigit((unsigned char) s[j + n]))
            n++;
        if (n > 0) {
            snprintf(buf, sizeof buf, "%.*se%.*s", (int) i, s, (int) (j + n - i - 1), s + i + 1);
            errno = 0;
            *out = strtod(buf, NULL);
            return true;
        }
    }
    snprintf(buf, sizeof buf, "%.*s", (int) i, s);
    *out = strtod(buf, NULL);
    return true;
}

static void drive(const char *rest, opennmsmodem_command *c) {
    double v;
    if (!vb_num(rest, &v)) {
        c->drive = OPENNMSMODEM_DRIVE_NOT_NUMERIC;
    } else if (v >= OPENNMSMODEM_DRIVE_MIN_DB && v <= 0.0) {
        c->drive = OPENNMSMODEM_DRIVE_DB;
        c->drive_db = (int) opennmsmodem_round_even(v);
    } else {
        c->drive = OPENNMSMODEM_DRIVE_OUT_OF_RANGE;
    }
}

typedef struct {
    const char *text;
    opennmsmodem_cmd_kind kind;
    int arg;
} exact_t;

static const exact_t EXACT[] = {
    {"DISCONNECT", OPENNMSMODEM_CMD_DISCONNECT, 0},
    {"ABORT", OPENNMSMODEM_CMD_ABORT, 0},
    {"LISTEN CQ", OPENNMSMODEM_CMD_CHAT, 1},
    {"CHAT ON", OPENNMSMODEM_CMD_CHAT, 1},
    {"CHAT OFF", OPENNMSMODEM_CMD_CHAT, 0},
    {"WINLINK SESSION", OPENNMSMODEM_CMD_WINLINK, 0},
    {"P2P SESSION", OPENNMSMODEM_CMD_P2P, 0},
    {"LISTEN ON", OPENNMSMODEM_CMD_LISTEN, 1},
    {"LISTEN OFF", OPENNMSMODEM_CMD_LISTEN, 0},
    {"PUBLIC ON", OPENNMSMODEM_CMD_PUBLIC, 1},
    {"PUBLIC OFF", OPENNMSMODEM_CMD_PUBLIC, 0},
    {"CWID ON", OPENNMSMODEM_CMD_CWID, 1},
    {"CWID OFF", OPENNMSMODEM_CMD_CWID, 0},
    {"COMPRESSION OFF", OPENNMSMODEM_CMD_COMPRESSION, OPENNMSMODEM_COMP_OFF},
    {"COMPRESSION ON", OPENNMSMODEM_CMD_COMPRESSION, OPENNMSMODEM_COMP_TEXT},
    {"COMPRESSION TEXT", OPENNMSMODEM_CMD_COMPRESSION, OPENNMSMODEM_COMP_TEXT},
    {"COMPRESSION FILES", OPENNMSMODEM_CMD_COMPRESSION, OPENNMSMODEM_COMP_FILES},
    {"IGNOREKISSDCD ON", OPENNMSMODEM_CMD_IGNORE_KISS_DCD, 1},
    {"IGNOREKISSDCD OFF", OPENNMSMODEM_CMD_IGNORE_KISS_DCD, 0},
    {"BW2300", OPENNMSMODEM_CMD_BW, OPENNMSMODEM_BW2300},
    {"BW2750", OPENNMSMODEM_CMD_BW, OPENNMSMODEM_BW2750},
    {"BW500", OPENNMSMODEM_CMD_BW, OPENNMSMODEM_BW500},
    {"CLEANTXBUFFER", OPENNMSMODEM_CMD_CLEAN_TX_BUFFER, 0},
    {"VERSION", OPENNMSMODEM_CMD_VERSION, 0},
#if OPENNMSMODEM_HAVE_GUI
    {"NMSGUI ON", OPENNMSMODEM_CMD_GUI, 1},
    {"NMSGUI OFF", OPENNMSMODEM_CMD_GUI, 0},
#endif
};

// Splits on single spaces, keeping empty fields; returns the number of fields (capped at max).
static size_t split(const char *line, char f[][OPENNMSMODEM_HOST_MAX_LINE + 1], size_t max) {
    size_t n = 0;
    const char *p = line;
    for (;;) {
        const char *e = strchr(p, ' ');
        size_t len = e ? (size_t) (e - p) : strlen(p);
        if (n < max) {
            size_t k = OPENNMSMODEM_MIN(len, (size_t) OPENNMSMODEM_HOST_MAX_LINE);
            memcpy(f[n], p, k);
            f[n][k] = 0;
        }
        n++;
        if (!e)
            break;
        p = e + 1;
    }
    return n;
}

// VARA compares command words byte for byte: "version" or "LISTEN on" are unknown commands.
static bool starts(const char *s, const char *p) {
    return strncmp(s, p, strlen(p)) == 0;
}

bool opennmsmodem_cmd_parse(const char *line, opennmsmodem_command *c) {
    char f[8][OPENNMSMODEM_HOST_MAX_LINE + 1];
    memset(c, 0, sizeof *c);
    if (strlen(line) > OPENNMSMODEM_HOST_MAX_LINE)
        return false;
    if (starts(line, "CONNECT ")) {
        size_t n = split(line, f, 8);
        if (n == 3) {
            c->kind = OPENNMSMODEM_CMD_CONNECT;
            return canonical_call(f[1], c->mycall) && call(f[2], c->remote);
        }
        if ((n == 5 || n == 6) && !strcmp(f[3], "VIA")) {
            c->kind = OPENNMSMODEM_CMD_CONNECT_VIA;
            if (!canonical_call(f[1], c->mycall) || !call(f[2], c->remote))
                return false;
            c->nvias = n - 4;
            for (size_t i = 0; i < c->nvias; i++)
                if (!canonical_call(f[4 + i], c->vias[i]))
                    return false;
            return true;
        }
        return false;
    }
    if (starts(line, "MYCALL ")) {
        // VARA skips the empty fields that follow a call ("MYCALL A  B" sets two calls); an empty first field
        // ("MYCALL  A") is an invalid call, and "MYCALL " has none (WRONG).
        size_t n = 0;
        for (const char *p = line + 7; *p;) {
            const char *e = strchr(p, ' ');
            size_t len = e ? (size_t) (e - p) : strlen(p);
            if (len) {
                if (n < 8) {
                    size_t k = OPENNMSMODEM_MIN(len, (size_t) OPENNMSMODEM_HOST_MAX_LINE);
                    memcpy(f[n], p, k);
                    f[n][k] = 0;
                }
                n++;
            }
            if (!e)
                break;
            p = e + 1;
        }
        c->kind = OPENNMSMODEM_CMD_MYCALL;
        if (n == 0 || n > 5 || line[7] == ' ') {
            c->invalid = true;
            return true;
        }
        c->ncalls = n;
        for (size_t i = 0; i < n; i++)
            if (!call(f[i], c->calls[i])) {
                c->invalid = true;
                c->ncalls = 0;
                return true;
            }
        return true;
    }
    if (starts(line, "GATEWAY ")) {
        c->kind = OPENNMSMODEM_CMD_GATEWAY;
        return true;
    }
    if (starts(line, "CQFRAME ")) {
        size_t n = split(line, f, 8);
        if (n < 2)
            return false;
        c->kind = OPENNMSMODEM_CMD_CQFRAME;
        // VARA HF refuses a third argument; VARA FM reads the call and ignores the rest of the line.
        c->extra_args = n > 3 || !f[n - 1][0];
        if (!cq_call(f[1], c->remote))
            return false;
        if (n >= 3 && f[2][0]) {
            c->has_bw = true;
            opennmsmodem_printable(f[2], c->bw_word, sizeof c->bw_word);
        }
        return true;
    }
    for (size_t i = 0; i < sizeof EXACT / sizeof *EXACT; i++)
        if (!strcmp(line, EXACT[i].text)) {
            c->kind = EXACT[i].kind;
            c->on = EXACT[i].arg != 0;
            if (c->kind == OPENNMSMODEM_CMD_COMPRESSION)
                c->comp = (opennmsmodem_compression) EXACT[i].arg;
            if (c->kind == OPENNMSMODEM_CMD_BW)
                c->bw = (opennmsmodem_bw) EXACT[i].arg;
            return true;
        }
    if (starts(line, "RETRIES ")) {
        double v;
        if (!vb_num(line + 8, &v))
            v = 0.0;
        double r = opennmsmodem_round_even(v);
        c->kind = OPENNMSMODEM_CMD_RETRIES;
        if (r >= 0.0 && r <= 255.0)
            c->retries = (uint8_t) r;
        else
            c->invalid = true;
        return true;
    }
    // TUNE OFF and TUNE ? are whole-line matches; any other line starting with "TUNE " sets the level and keys the
    // tune tone ("TUNE  ?" is such a line, with a level that is not a number).
    if (!strcmp(line, "TUNE OFF")) {
        c->kind = OPENNMSMODEM_CMD_TUNE_OFF;
        return true;
    }
    if (!strcmp(line, "TUNE ?")) {
        c->kind = OPENNMSMODEM_CMD_TUNE_QUERY;
        return true;
    }
    if (starts(line, "TUNE ")) {
        c->kind = OPENNMSMODEM_CMD_TUNE;
        drive(line + 5, c);
        return true;
    }
    if (starts(line, "DRIVELEVEL ")) {
        c->kind = OPENNMSMODEM_CMD_DRIVE_LEVEL;
        drive(line + 11, c);
        return true;
    }
    return false;
}

void opennmsmodem_printable(const char *s, char *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; s[i] && k + 1 < cap; i++) {
        unsigned char c = (unsigned char) s[i];
        if (c >= 0x80) {
            out[k++] = '?';
            while ((unsigned char) s[i + 1] >= 0x80 && (unsigned char) s[i + 1] < 0xC0)
                i++;
            continue;
        }
        out[k++] = (c >= 0x21 && c <= 0x7E) || c == ' ' ? (char) c : '?';
    }
    out[k] = 0;
}

void opennmsmodem_shown_call(const char *c, char *out, size_t cap) {
    char v[64];
    snprintf(v, sizeof v, "%s", c);
    if (strlen(v) == 9 && v[7] == '-' && strchr("RTXL", v[8]) && v[8])
        memmove(v + 7, v + 8, 2);
    opennmsmodem_printable(v, out, cap);
    for (char *p = out; *p; p++)
        if (*p == ' ')
            *p = '?';
}

void opennmsmodem_fmt_f64(double v, char *out, size_t cap) {
    if (isnan(v)) {
        snprintf(out, cap, "NaN");
        return;
    }
    if (isinf(v)) {
        snprintf(out, cap, v < 0 ? "-inf" : "inf");
        return;
    }
    int prec = 1;
    char e[64];
    for (; prec <= 17; prec++) {
        snprintf(e, sizeof e, "%.*e", prec - 1, v);
        if (strtod(e, NULL) == v)
            break;
    }
    // Digits and exponent of the shortest representation, rewritten without exponent.
    char digits[32];
    size_t nd = 0;
    const char *p = e;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        p++;
    }
    for (; *p && *p != 'e'; p++)
        if (*p != '.')
            digits[nd++] = *p;
    int exp = atoi(p + 1);
    while (nd > 1 && digits[nd - 1] == '0')
        nd--;
    char buf[400];
    size_t k = 0;
    if (neg)
        buf[k++] = '-';
    if (exp < 0) {
        buf[k++] = '0';
        buf[k++] = '.';
        for (int i = 0; i < -exp - 1; i++)
            buf[k++] = '0';
        for (size_t i = 0; i < nd; i++)
            buf[k++] = digits[i];
    } else {
        for (int i = 0; i <= exp; i++)
            buf[k++] = (size_t) i < nd ? digits[i] : '0';
        if ((size_t) exp + 1 < nd) {
            buf[k++] = '.';
            for (size_t i = (size_t) exp + 1; i < nd; i++)
                buf[k++] = digits[i];
        }
    }
    buf[k] = 0;
    snprintf(out, cap, "%s", buf);
}

void opennmsmodem_cmd_describe(const opennmsmodem_command *c, char *b, size_t cap) {
    static const char *const comp[] = {"Off", "Text", "Files"};
    static const char *const bw[] = {"Hz500", "Hz2300", "Hz2750"};
    const char *tf = c->on ? "true" : "false";
    char drive_text[32];
    if (c->drive == OPENNMSMODEM_DRIVE_DB)
        snprintf(drive_text, sizeof drive_text, "Db(%d)", c->drive_db);
    else
        snprintf(drive_text, sizeof drive_text, "%s", c->drive == OPENNMSMODEM_DRIVE_OUT_OF_RANGE ? "OutOfRange" : "NotNumeric");
    switch (c->kind) {
        case OPENNMSMODEM_CMD_CONNECT:
            snprintf(b, cap, "Connect { mycall: \"%s\", remote: \"%s\" }", c->mycall, c->remote);
            break;
        case OPENNMSMODEM_CMD_CONNECT_VIA:
            if (c->nvias == 2)
                snprintf(b, cap, "ConnectVia { mycall: \"%s\", remote: \"%s\", vias: [\"%s\", \"%s\"] }", c->mycall, c->remote, c->vias[0], c->vias[1]);
            else
                snprintf(b, cap, "ConnectVia { mycall: \"%s\", remote: \"%s\", vias: [\"%s\"] }", c->mycall, c->remote, c->vias[0]);
            break;
        case OPENNMSMODEM_CMD_MYCALL:
            if (c->invalid)
                snprintf(b, cap, "Mycall(Err(Invalid))");
            else {
                size_t n = (size_t) snprintf(b, cap, "Mycall(Ok([");
                for (size_t i = 0; i < c->ncalls && n < cap; i++)
                    n += (size_t) snprintf(b + n, cap - n, "%s\"%s\"", i ? ", " : "", c->calls[i]);
                if (n < cap)
                    snprintf(b + n, cap - n, "]))");
            }
            break;
        case OPENNMSMODEM_CMD_GATEWAY:
            snprintf(b, cap, "Gateway");
            break;
        case OPENNMSMODEM_CMD_CQFRAME:
            if (c->has_bw)
                snprintf(b, cap, "CqFrame { call: \"%s\", bw: Some(\"%s\") }", c->remote, c->bw_word);
            else
                snprintf(b, cap, "CqFrame { call: \"%s\", bw: None }", c->remote);
            break;
        case OPENNMSMODEM_CMD_DISCONNECT:
            snprintf(b, cap, "Disconnect");
            break;
        case OPENNMSMODEM_CMD_ABORT:
            snprintf(b, cap, "Abort");
            break;
        case OPENNMSMODEM_CMD_CHAT:
            snprintf(b, cap, "Chat(%s)", tf);
            break;
        case OPENNMSMODEM_CMD_WINLINK:
            snprintf(b, cap, "WinlinkSession");
            break;
        case OPENNMSMODEM_CMD_P2P:
            snprintf(b, cap, "P2pSession");
            break;
        case OPENNMSMODEM_CMD_RETRIES:
            if (c->invalid)
                snprintf(b, cap, "Retries(Err(Invalid))");
            else
                snprintf(b, cap, "Retries(Ok(%u))", c->retries);
            break;
        case OPENNMSMODEM_CMD_LISTEN:
            snprintf(b, cap, "Listen(%s)", tf);
            break;
        case OPENNMSMODEM_CMD_PUBLIC:
            snprintf(b, cap, "Public(%s)", tf);
            break;
        case OPENNMSMODEM_CMD_CWID:
            snprintf(b, cap, "Cwid(%s)", tf);
            break;
        case OPENNMSMODEM_CMD_COMPRESSION:
            snprintf(b, cap, "Compression(%s)", comp[c->comp]);
            break;
        case OPENNMSMODEM_CMD_IGNORE_KISS_DCD:
            snprintf(b, cap, "IgnoreKissDcd(%s)", tf);
            break;
        case OPENNMSMODEM_CMD_BW:
            snprintf(b, cap, "Bw(%s)", bw[c->bw]);
            break;
        case OPENNMSMODEM_CMD_TUNE_OFF:
            snprintf(b, cap, "TuneOff");
            break;
        case OPENNMSMODEM_CMD_TUNE_QUERY:
            snprintf(b, cap, "TuneQuery");
            break;
        case OPENNMSMODEM_CMD_TUNE:
            snprintf(b, cap, "Tune(%s)", drive_text);
            break;
        case OPENNMSMODEM_CMD_DRIVE_LEVEL:
            snprintf(b, cap, "DriveLevel(%s)", drive_text);
            break;
        case OPENNMSMODEM_CMD_CLEAN_TX_BUFFER:
            snprintf(b, cap, "CleanTxBuffer");
            break;
        case OPENNMSMODEM_CMD_VERSION:
            snprintf(b, cap, "Version");
            break;
#if OPENNMSMODEM_HAVE_GUI
        case OPENNMSMODEM_CMD_GUI:
            snprintf(b, cap, "Gui(%s)", tf);
            break;
#endif
    }
}
