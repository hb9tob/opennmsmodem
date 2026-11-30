/// @file port_audio_windows.c
/// @brief Windows audio port: the driver table, the log hook, the monotonic clock and the high-resolution timer (the contract is
///        port/audio/opennmsmodem_port_audio.h).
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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdarg.h>
#include <stdio.h>

#include "audio_windows.h"
#include "opennmsmodem_port_system.h"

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

static const opennmsmodem_audio_driver *const drivers[] = {&opennmsmodem_windows_driver_wasapi};

size_t opennmsmodem_port_audio_drivers(const opennmsmodem_audio_driver *const **list) {
    *list = drivers;
    return sizeof drivers / sizeof drivers[0];
}

uint64_t opennmsmodem_port_audio_clock_ns(void) {
    return (uint64_t) opennmsmodem_system_mono_ns();
}

// A high-resolution waitable timer wakes within a fraction of a millisecond where the system has one (Windows 10 1803 and
// later); otherwise the ordinary timer is used and the wake-up is rounded to the system tick. The remainder after a wake-up
// is waited again, so the call never returns early.
void opennmsmodem_port_audio_sleep_until_ns(uint64_t t) {
    static __thread HANDLE timer;
    if (!timer) {
        timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer)
            timer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    }
    for (;;) {
        uint64_t now = opennmsmodem_port_audio_clock_ns();
        if (now >= t)
            return;
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG) ((t - now) / 100); // Negative: relative, in units of 100 ns.
        if (due.QuadPart == 0)
            due.QuadPart = -1;
        if (!timer || !SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            Sleep(1);
            continue;
        }
        WaitForSingleObject(timer, INFINITE);
    }
}
