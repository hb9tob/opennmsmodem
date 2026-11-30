/// @file helper_windows.c
/// @brief Windows release helper: another instance of this executable, started in advance, that waits for a request and
///        runs the release tool once the program has ended. Windows has no fork(), so the helper is the same executable
///        started with a marker in its environment; opennmsmodem_system_init() recognises the marker before anything else
///        runs, and the process only waits, so it needs nothing of the program. The request is an event the helper
///        inherits, set by one call that a handler can make.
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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "opennmsmodem_port_system.h"
#include "system_windows.h"

#define TOOL_CAP 4096
#define HELPER_WAIT_MS 2000 // Time the helper gives the program to end after a request.
#define STOP_WAIT_MS 1000   // Time a helper without a request gets to end after it is stopped.
#define MARKER_NAME L"OPENNMSMODEM_RELEASE_HELPER"
#define MARKER_CAP (TOOL_CAP + 64)

static HANDLE request_event;
static HANDLE helper_process;
static volatile LONG requested;

// The helper side: marker "<parent id>:<event handle>:<tool>". Returns for a normal start, never for a helper.
void opennmsmodem_winsys_helper_main(void) {
    static wchar_t v[MARKER_CAP];
    DWORD n = GetEnvironmentVariableW(MARKER_NAME, v, MARKER_CAP);
    if (n == 0 || n >= MARKER_CAP)
        return;
    wchar_t *end;
    unsigned long ppid = wcstoul(v, &end, 10);
    if (*end != L':')
        ExitProcess(2);
    unsigned long long hv = wcstoull(end + 1, &end, 10);
    if (*end != L':')
        ExitProcess(2);
    const wchar_t *tool = end + 1;
    // The helper must outlive the console of the program and must not be stopped by the interrupt that stops the program.
    SetConsoleCtrlHandler(NULL, TRUE);
    HANDLE wait[2] = {(HANDLE) (uintptr_t) hv, OpenProcess(SYNCHRONIZE, FALSE, ppid)};
    DWORD count = wait[1] ? 2 : 1;
    // The request has the lower index, so a request made just before the program ended still wins.
    if (WaitForMultipleObjects(count, wait, FALSE, INFINITE) != WAIT_OBJECT_0)
        ExitProcess(0); // The program ended without asking for the tool.
    if (wait[1])
        WaitForSingleObject(wait[1], HELPER_WAIT_MS);
    wchar_t cmd[TOOL_CAP + 4];
    swprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\"", tool);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    // The tool starts with the environment of the program less the marker, so it is not taken for a helper.
    SetEnvironmentVariableW(MARKER_NAME, NULL);
    if (CreateProcessW(tool, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    ExitProcess(0);
}

void opennmsmodem_system_helper_stop(void) {
    HANDLE p = helper_process;
    helper_process = NULL;
    if (p) {
        // A helper that has a request is left alone: it waits for the program to end and then runs the tool.
        if (!requested) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, STOP_WAIT_MS);
        }
        CloseHandle(p);
    }
    HANDLE e = request_event;
    request_event = NULL;
    if (e)
        CloseHandle(e);
}

int opennmsmodem_system_helper_start(const char *tool) {
    opennmsmodem_system_helper_stop();
    if (!tool || !*tool)
        return 0;
    wchar_t wtool[TOOL_CAP], exe[TOOL_CAP], cmd[TOOL_CAP + 4];
    // A relative name would be run from the working directory, so it is refused.
    if (!opennmsmodem_system_path_absolute(tool) || strlen(tool) >= TOOL_CAP || opennmsmodem_winsys_wide(tool, wtool, TOOL_CAP) != 0) {
        errno = EINVAL;
        return -1;
    }
    DWORD en = GetModuleFileNameW(NULL, exe, TOOL_CAP);
    if (en == 0 || en >= TOOL_CAP) {
        errno = ENAMETOOLONG;
        return -1;
    }
    SECURITY_ATTRIBUTES sa = {.nLength = sizeof sa, .lpSecurityDescriptor = NULL, .bInheritHandle = TRUE};
    HANDLE ev = CreateEventW(&sa, TRUE, FALSE, NULL);
    if (!ev) {
        errno = ENOMEM;
        return -1;
    }
    static wchar_t marker[MARKER_CAP];
    swprintf(marker, MARKER_CAP, L"%lu:%llu:%ls", (unsigned long) GetCurrentProcessId(), (unsigned long long) (uintptr_t) ev, wtool);
    // Only the event is inherited, not every inheritable handle of the program.
    char attr_buf[256];
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST) attr_buf;
    SIZE_T need = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &need);
    if (need > sizeof attr_buf || !InitializeProcThreadAttributeList(attrs, 1, 0, &need)) {
        CloseHandle(ev);
        errno = ENOMEM;
        return -1;
    }
    HANDLE inherit[1] = {ev};
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, NULL, NULL);
    STARTUPINFOEXW si;
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.lpAttributeList = attrs;
    swprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\"", exe);
    SetEnvironmentVariableW(MARKER_NAME, marker);
    PROCESS_INFORMATION pi;
    // The helper leaves a job of the program that would end it with the program (as a launcher may set up), when allowed.
    DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
    BOOL ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, flags | CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si.StartupInfo, &pi);
    if (!ok)
        ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, flags, NULL, NULL, &si.StartupInfo, &pi);
    DWORD err = GetLastError();
    SetEnvironmentVariableW(MARKER_NAME, NULL);
    DeleteProcThreadAttributeList(attrs);
    if (!ok) {
        CloseHandle(ev);
        errno = err == ERROR_ACCESS_DENIED ? EACCES : ENOENT;
        return -1;
    }
    CloseHandle(pi.hThread);
    helper_process = pi.hProcess;
    request_event = ev;
    requested = 0;
    return 0;
}

// Setting an event is a single call that takes no lock, and the error codes of the caller are kept.
void opennmsmodem_system_helper_request(void) {
    HANDLE e = request_event;
    if (!e)
        return;
    DWORD saved = GetLastError();
    int saved_errno = errno;
    SetEvent(e);
    requested = 1;
    errno = saved_errno;
    SetLastError(saved);
}
