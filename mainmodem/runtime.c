/// @file runtime.c
/// @brief Run-time helpers of the program: the sound-card sample grid and the per-run seed.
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

#include "runtime.h"
#include "opennmsmodem_port_system.h"

double opennmsmodem_quantise(double x) {
    const double ulp_one = 4503599627370496.0;
    double y = opennmsmodem_clamp(x, -1.0, 1.0) * 32767.0;
    double r = (fabs(y) + ulp_one) - ulp_one;
    return copysign(r, y) / 32767.0;
}

uint64_t opennmsmodem_runtime_seed(void) {
    int64_t sec;
    int32_t usec;
    opennmsmodem_system_wall(&sec, &usec);
    uint64_t h = 0xcbf29ce484222325ULL;
    h = opennmsmodem_fnv(h, &sec, sizeof sec);
    h = opennmsmodem_fnv(h, &usec, sizeof usec);
    unsigned long pid = opennmsmodem_system_pid();
    h = opennmsmodem_fnv(h, &pid, sizeof pid);
    return h;
}
