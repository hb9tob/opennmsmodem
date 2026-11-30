/// @file port_audio_linux.c
/// @brief Linux audio port: the drivers that were built, the monotonic clock and the log hook.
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

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "audio_linux.h"

static const opennmsmodem_audio_host *host_services;

void opennmsmodem_port_audio_init(const opennmsmodem_audio_host *host) {
    host_services = host;
}

void opennmsmodem_audio_port_log(opennmsmodem_audio_log_level level, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (host_services && host_services->log)
        host_services->log(level, msg);
}

// The first driver is the default of --audio: ALSA when it is built, otherwise PulseAudio.
static const opennmsmodem_audio_driver *const drivers[] = {
#ifdef OPENNMSMODEM_HAVE_ALSA
    &opennmsmodem_linux_driver_alsa,
#endif
#ifdef OPENNMSMODEM_HAVE_PULSE
    &opennmsmodem_linux_driver_pulse,
#endif
    NULL, // keeps the array non-empty when no driver is built
};

size_t opennmsmodem_port_audio_drivers(const opennmsmodem_audio_driver *const **list) {
    *list = drivers;
    return sizeof drivers / sizeof drivers[0] - 1;
}

uint64_t opennmsmodem_port_audio_clock_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t) t.tv_sec * 1000000000ULL + (uint64_t) t.tv_nsec;
}

void opennmsmodem_port_audio_sleep_until_ns(uint64_t t) {
    struct timespec ts = {(time_t) (t / 1000000000ULL), (long) (t % 1000000000ULL)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}
