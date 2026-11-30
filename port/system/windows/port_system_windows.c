/// @file port_system_windows.c
/// @brief Windows system port: QueryPerformanceCounter clock, thread priorities with MMCSS, console control events and the
///        unhandled-exception filter, the share-mode lock of the PID file, links refused with FILE_FLAG_OPEN_REPARSE_POINT
///        and the parent-process handle (the contract is port/system/opennmsmodem_port_system.h).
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

#include <avrt.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <psapi.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tlhelp32.h>
#include <wchar.h>

#include "opennmsmodem_port_system.h"
#include "system_windows.h"

#define PATH_CAP 4096
#define TRACE_FRAMES 32

// ---------------------------------------------------------------------------------------------------------------------
// Helpers shared with the release helper

int opennmsmodem_winsys_wide(const char *utf8, wchar_t *out, size_t cap) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out, (int) cap);
    return n > 0 ? 0 : -1;
}

static int errno_of(DWORD e) {
    switch (e) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
            return ENOENT;
        case ERROR_ACCESS_DENIED:
        case ERROR_PRIVILEGE_NOT_HELD:
            return EACCES;
        case ERROR_ALREADY_EXISTS:
        case ERROR_FILE_EXISTS:
            return EEXIST;
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            return EBUSY;
        case ERROR_FILENAME_EXCED_RANGE:
            return ENAMETOOLONG;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
            return ENOMEM;
        case ERROR_DIRECTORY:
            return ENOTDIR;
        default:
            return EIO;
    }
}

// Writes the message of a Windows error code as one UTF-8 line.
void opennmsmodem_winsys_error_text(unsigned long code, char *out, size_t cap) {
    if (!cap)
        return;
    wchar_t w[256];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, w, (DWORD) (sizeof w / sizeof *w), NULL);
    while (n > 0 && (w[n - 1] == L'\r' || w[n - 1] == L'\n' || w[n - 1] == L' ' || w[n - 1] == L'.'))
        n--;
    w[n] = 0;
    if (n == 0 || WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int) cap, NULL, NULL) <= 0)
        snprintf(out, cap, "Windows error %lu", code);
}

static void say_last(char *err, size_t cap) {
    if (err && cap)
        opennmsmodem_winsys_error_text(GetLastError(), err, cap);
}

// ---------------------------------------------------------------------------------------------------------------------
// Clocks and calendar

static LARGE_INTEGER qpc_freq;
static HANDLE parent_handle;     // Process that started the program, NULL when unknown.
static bool parent_gone_at_init; // The recorded parent had already ended (or its identifier was reused).
static bool parent_watched;

static unsigned long parent_id_of_self(void) {
    DWORD self = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof pe;
    unsigned long parent = 0;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (pe.th32ProcessID == self) {
            parent = pe.th32ParentProcessID;
            break;
        }
    CloseHandle(snap);
    return parent;
}

static ULONGLONG creation_time(HANDLE p) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(p, &c, &e, &k, &u))
        return 0;
    return ((ULONGLONG) c.dwHighDateTime << 32) | c.dwLowDateTime;
}

// Runs the release helper when this process was started as one (see helper_windows.c); returns only for the normal program.
void opennmsmodem_system_init(void) {
    static bool done;
    if (done)
        return;
    done = true;
    opennmsmodem_winsys_helper_main();
    QueryPerformanceFrequency(&qpc_freq);
    SetConsoleOutputCP(CP_UTF8);
    // A process identifier can be reused: the recorded parent counts only when it started before this process did.
    unsigned long ppid = parent_id_of_self();
    if (ppid) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ppid);
        if (p) {
            if (creation_time(p) <= creation_time(GetCurrentProcess()))
                parent_handle = p;
            else
                CloseHandle(p);
        } else {
            parent_gone_at_init = true;
        }
    }
}

int64_t opennmsmodem_system_mono_ns(void) {
    LARGE_INTEGER t;
    if (!qpc_freq.QuadPart)
        QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&t);
    // Whole seconds and the remainder are scaled apart, so the product cannot overflow.
    int64_t sec = t.QuadPart / qpc_freq.QuadPart, rem = t.QuadPart % qpc_freq.QuadPart;
    return sec * 1000000000LL + rem * 1000000000LL / qpc_freq.QuadPart;
}

static ULONGLONG filetime_u64(FILETIME f) {
    return ((ULONGLONG) f.dwHighDateTime << 32) | f.dwLowDateTime;
}

double opennmsmodem_system_cpu_seconds(void) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        return 0;
    return 1e-7 * (double) (filetime_u64(k) + filetime_u64(u));
}

// The precise system clock exists from Windows 8 on; older systems give the clock of the system tick.
typedef VOID(WINAPI *precise_time_fn)(LPFILETIME);

static void system_time_filetime(FILETIME *f) {
    static precise_time_fn precise;
    static int looked_up;
    if (!looked_up) {
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        FARPROC p = k ? GetProcAddress(k, "GetSystemTimePreciseAsFileTime") : NULL;
        memcpy(&precise, &p, sizeof precise < sizeof p ? sizeof precise : sizeof p);
        looked_up = 1;
    }
    if (precise)
        precise(f);
    else
        GetSystemTimeAsFileTime(f);
}

void opennmsmodem_system_wall(int64_t *sec, int32_t *usec) {
    FILETIME f;
    system_time_filetime(&f);
    // FILETIME counts 100 ns from 1601-01-01; the difference to 1970-01-01 is 11644473600 s.
    ULONGLONG t = filetime_u64(f) - 116444736000000000ULL;
    *sec = (int64_t) (t / 10000000ULL);
    *usec = (int32_t) (t % 10000000ULL / 10);
}

bool opennmsmodem_system_gmtime(int64_t sec, struct tm *out) {
    __time64_t t = (__time64_t) sec;
    return _gmtime64_s(out, &t) == 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Process information

int opennmsmodem_system_cores(void) {
    DWORD_PTR proc, sys;
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys) && proc) {
        int n = 0;
        for (; proc; proc &= proc - 1)
            n++;
        return n;
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int) si.dwNumberOfProcessors : 1;
}

unsigned long opennmsmodem_system_pid(void) {
    return GetCurrentProcessId();
}

bool opennmsmodem_system_privileged(void) {
    HANDLE tok;
    bool elevated = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION e;
        DWORD n;
        if (GetTokenInformation(tok, TokenElevation, &e, sizeof e, &n))
            elevated = e.TokenIsElevated != 0;
        CloseHandle(tok);
    }
    return elevated;
}

// The account number is the relative identifier (the last sub-authority) of the user SID of the process. An elevated
// process of the same user keeps that SID, so "the person who started the program" is the same with and without elevation.
long opennmsmodem_system_default_host_account(void) {
    HANDLE tok;
    long rid = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
        return 0;
    union {
        TOKEN_USER u;
        BYTE raw[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_USER)];
    } buf;
    DWORD n;
    if (GetTokenInformation(tok, TokenUser, &buf, sizeof buf, &n)) {
        DWORD cnt = *GetSidSubAuthorityCount(buf.u.User.Sid);
        if (cnt > 0)
            rid = (long) *GetSidSubAuthority(buf.u.User.Sid, cnt - 1);
    }
    CloseHandle(tok);
    return rid;
}

bool opennmsmodem_system_path_absolute(const char *path) {
    if (!path)
        return false;
    bool drive = ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':' && (path[2] == '\\' || path[2] == '/');
    bool unc = (path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/');
    return drive || unc;
}

bool opennmsmodem_system_config_path(char *path, size_t cap) {
    if (opennmsmodem_system_privileged())
        return false;
    const char *base = getenv("APPDATA");
    if (!base || !*base)
        return false;
    int n = snprintf(path, cap, "%s\\opennmsmodem\\opennmsmodem.conf", base);
    if (n <= 0 || (size_t) n >= cap)
        return false;
    wchar_t w[PATH_CAP];
    if (opennmsmodem_winsys_wide(path, w, PATH_CAP) != 0)
        return false;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ---------------------------------------------------------------------------------------------------------------------
// Scheduling

int opennmsmodem_system_set_cpu(int cpu, char *err, size_t cap) {
    if (cpu < 0 || cpu >= (int) (8 * sizeof(DWORD_PTR))) {
        snprintf(err, cap, "processor %d is outside the first processor group", cpu);
        return -1;
    }
    if (!SetProcessAffinityMask(GetCurrentProcess(), (DWORD_PTR) 1 << cpu)) {
        say_last(err, cap);
        return -1;
    }
    return 0;
}

// Priority 50 and above is the time-critical level, the rest is the highest ordinary level; both are raised further by the
// "Pro Audio" task of the multimedia class scheduler, which keeps the audio thread running while the system is busy.
static int level_of(int priority) {
    return priority >= 50 ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_HIGHEST;
}

int opennmsmodem_system_set_rt_priority(int priority, char *err, size_t cap) {
    if (!SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS)) {
        say_last(err, cap);
        return -1;
    }
    if (!SetThreadPriority(GetCurrentThread(), level_of(priority))) {
        say_last(err, cap);
        return -1;
    }
    DWORD task = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    if (mm)
        AvSetMmThreadPriority(mm, AVRT_PRIORITY_CRITICAL);
    return 0;
}

int opennmsmodem_system_thread_rt_priority(pthread_t th, int priority) {
    HANDLE h = (HANDLE) pthread_gethandle(th);
    if (!h)
        return -1;
    return SetThreadPriority(h, priority > 0 ? level_of(priority) : THREAD_PRIORITY_NORMAL) ? 0 : -1;
}

// Windows cannot pin the whole address space; the minimum working set is raised instead, so the pages in use stay resident.
int opennmsmodem_system_lock_memory(char *note, size_t cap) {
    PROCESS_MEMORY_COUNTERS pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) {
        say_last(note, cap);
        return -1;
    }
    SIZE_T margin = (SIZE_T) 64 << 20;
    SIZE_T lo = pmc.WorkingSetSize + margin, hi = lo + ((SIZE_T) 256 << 20);
    if (!SetProcessWorkingSetSize(GetCurrentProcess(), lo, hi)) {
        say_last(note, cap);
        return -1;
    }
    snprintf(note, cap, "memory is not pinned on Windows: the minimum working set was raised to %llu MiB", (unsigned long long) (lo >> 20));
    return 1;
}

// ---------------------------------------------------------------------------------------------------------------------
// Interruption

static opennmsmodem_system_handlers handlers;
static HANDLE watchdog_timer;
static SRWLOCK watchdog_lock = SRWLOCK_INIT;

void opennmsmodem_system_write_stderr(const char *text, size_t len) {
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    DWORD w;
    if (h && h != INVALID_HANDLE_VALUE)
        WriteFile(h, text, (DWORD) len, &w, NULL);
}

// The console-control handler runs on a thread the system creates for the event. The closing events end the process when the
// handler returns, so it waits: the main thread ends the process itself once the transmitter is released.
static BOOL WINAPI on_console_event(DWORD ev) {
    switch (ev) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
            if (handlers.stop)
                handlers.stop();
            return TRUE;
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (handlers.stop)
                handlers.stop();
            Sleep(INFINITE);
            return TRUE;
        default:
            return FALSE;
    }
}

static void CALLBACK on_watchdog_timer(PVOID arg, BOOLEAN fired) {
    (void) arg;
    (void) fired;
    if (handlers.watchdog)
        handlers.watchdog();
    // The process may be hung inside the loader or a driver: it is ended without running exit handlers.
    TerminateProcess(GetCurrentProcess(), 130);
}

void opennmsmodem_system_watchdog(unsigned seconds) {
    AcquireSRWLockExclusive(&watchdog_lock);
    if (seconds == 0) {
        if (watchdog_timer) {
            DeleteTimerQueueTimer(NULL, watchdog_timer, NULL);
            watchdog_timer = NULL;
        }
    } else if (watchdog_timer) {
        ChangeTimerQueueTimer(NULL, watchdog_timer, seconds * 1000UL, 0);
    } else {
        CreateTimerQueueTimer(&watchdog_timer, NULL, on_watchdog_timer, NULL, seconds * 1000UL, 0, WT_EXECUTEONLYONCE);
    }
    ReleaseSRWLockExclusive(&watchdog_lock);
}

void opennmsmodem_system_request_stop(void) {
    if (handlers.stop)
        handlers.stop();
}

static const char *cause_of(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_STACK_OVERFLOW:
            return "SIGSEGV";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_DATATYPE_MISALIGNMENT:
            return "SIGBUS";
        case EXCEPTION_FLT_DENORMAL_OPERAND:
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:
        case EXCEPTION_FLT_INEXACT_RESULT:
        case EXCEPTION_FLT_INVALID_OPERATION:
        case EXCEPTION_FLT_OVERFLOW:
        case EXCEPTION_FLT_STACK_CHECK:
        case EXCEPTION_FLT_UNDERFLOW:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_INT_OVERFLOW:
            return "SIGFPE";
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
            return "SIGILL";
        default:
            return NULL;
    }
}

static void write_hex(unsigned long long v) {
    char b[2 + 16 + 1];
    int i = (int) sizeof b;
    b[--i] = '\n';
    do {
        b[--i] = "0123456789abcdef"[v & 15];
        v >>= 4;
    } while (v);
    b[--i] = 'x';
    b[--i] = '0';
    opennmsmodem_system_write_stderr(b + i, sizeof b - (size_t) i);
}

// Reports the cause and the return addresses of the call chain (resolve them with addr2line against the executable).
static void report_fatal(const char *cause) {
    if (handlers.fatal)
        handlers.fatal(cause);
    static const char head[] = "opennmsmodem: fatal signal ";
    opennmsmodem_system_write_stderr(head, sizeof head - 1);
    opennmsmodem_system_write_stderr(cause, strlen(cause));
    opennmsmodem_system_write_stderr("\n", 1);
    void *frames[TRACE_FRAMES];
    USHORT n = CaptureStackBackTrace(0, TRACE_FRAMES, frames, NULL);
    for (USHORT i = 0; i < n; i++)
        write_hex((unsigned long long) (uintptr_t) frames[i]);
}

static LONG WINAPI on_exception(EXCEPTION_POINTERS *info) {
    static volatile LONG once;
    const char *cause = cause_of(info->ExceptionRecord->ExceptionCode);
    if (cause && InterlockedExchange(&once, 1) == 0)
        report_fatal(cause);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void on_abort(int sig) {
    (void) sig;
    report_fatal("SIGABRT");
    signal(SIGABRT, SIG_DFL);
    raise(SIGABRT);
}

void opennmsmodem_system_trap(const opennmsmodem_system_handlers *h) {
    handlers = *h;
    SetConsoleCtrlHandler(on_console_event, TRUE);
    SetUnhandledExceptionFilter(on_exception);
    // abort() would show a dialog and end the process without a trace; the handler reports and then lets it end as usual.
#ifdef _UCRT
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    signal(SIGABRT, on_abort);
    // The error mode keeps the system from asking the person about a crash while the transmitter is keyed.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
}

// ---------------------------------------------------------------------------------------------------------------------
// Single instance and parent watch

// The PID file is opened with a share mode that does not allow another writer, which is the lock: a second open for writing
// fails with a sharing violation for as long as this process holds the handle, and the system drops it when the process
// ends, however it ends. The file is deleted when the handle closes, so a normal exit and a fatal end remove it alike.
static volatile HANDLE pid_handle = INVALID_HANDLE_VALUE;

void opennmsmodem_system_instance_release(void) {
    HANDLE h = pid_handle;
    if (h == INVALID_HANDLE_VALUE)
        return;
    pid_handle = INVALID_HANDLE_VALUE;
    CloseHandle(h);
}

static void instance_atexit(void) {
    opennmsmodem_system_instance_release();
}

int opennmsmodem_system_instance_lock(const char *path, char *err, size_t cap) {
    wchar_t w[PATH_CAP];
    if (strlen(path) >= PATH_CAP || opennmsmodem_winsys_wide(path, w, PATH_CAP) != 0) {
        snprintf(err, cap, "the file name is too long or is not valid UTF-8");
        return -1;
    }
    HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION)
            return 1;
        opennmsmodem_winsys_error_text(e, err, cap);
        return -1;
    }
    // Only a plain file with a single name is accepted, as on the other systems.
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nNumberOfLinks != 1) {
        snprintf(err, cap, "not a plain file with a single link");
        // The file was opened to be deleted on close: a file that is not ours must not be removed.
        FILE_DISPOSITION_INFO keep = {.DeleteFile = FALSE};
        SetFileInformationByHandle(h, FileDispositionInfo, &keep, sizeof keep);
        CloseHandle(h);
        return -1;
    }
    char text[32];
    int n = snprintf(text, sizeof text, "%lu\n", (unsigned long) GetCurrentProcessId());
    DWORD wrote = 0;
    if (!SetEndOfFile(h) || !WriteFile(h, text, (DWORD) n, &wrote, NULL) || wrote != (DWORD) n) {
        say_last(err, cap);
        CloseHandle(h);
        return -1;
    }
    pid_handle = h;
    atexit(instance_atexit);
    return 0;
}

bool opennmsmodem_system_parent_watch(char *warn, size_t cap) {
    parent_watched = true;
    if (cap)
        warn[0] = 0;
    return opennmsmodem_system_parent_alive();
}

// A process handle becomes signalled when the process ends, which is checked without waiting.
bool opennmsmodem_system_parent_alive(void) {
    if (!parent_watched)
        return true;
    if (parent_gone_at_init)
        return false;
    return !parent_handle || WaitForSingleObject(parent_handle, 0) == WAIT_TIMEOUT;
}

// ---------------------------------------------------------------------------------------------------------------------
// Files

// A name that resolves to a link (a symbolic link, a junction) is refused: the file is opened as the link itself and the
// attributes are checked before anything is written. The handle is not inherited and others may read, write and rename.
FILE *opennmsmodem_system_fopen_private(const char *path, opennmsmodem_system_file_mode mode, long long *size) {
    wchar_t w[PATH_CAP];
    if (strlen(path) >= PATH_CAP || opennmsmodem_winsys_wide(path, w, PATH_CAP) != 0) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    bool append = mode == OPENNMSMODEM_SYSTEM_FILE_APPEND;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        errno = errno_of(GetLastError());
        return NULL;
    }
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info)) {
        errno = errno_of(GetLastError());
        CloseHandle(h);
        return NULL;
    }
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        errno = (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? ELOOP : EISDIR;
        CloseHandle(h);
        return NULL;
    }
    long long len = ((long long) info.nFileSizeHigh << 32) | info.nFileSizeLow;
    if (!append) {
        SetFilePointer(h, 0, NULL, FILE_BEGIN);
        if (!SetEndOfFile(h)) {
            errno = errno_of(GetLastError());
            CloseHandle(h);
            return NULL;
        }
        len = 0;
    }
    int fd = _open_osfhandle((intptr_t) h, (append ? _O_APPEND : 0) | _O_BINARY | _O_NOINHERIT);
    if (fd < 0) {
        CloseHandle(h);
        errno = EMFILE;
        return NULL;
    }
    FILE *f = _fdopen(fd, append ? "ab" : "wb");
    if (!f) {
        int e = errno;
        _close(fd);
        errno = e;
        return NULL;
    }
    if (size)
        *size = len;
    return f;
}

bool opennmsmodem_system_is_link(const char *path) {
    wchar_t w[PATH_CAP];
    if (opennmsmodem_winsys_wide(path, w, PATH_CAP) != 0)
        return true;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        return e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND;
    }
    return (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

int opennmsmodem_system_replace(const char *from, const char *to) {
    wchar_t a[PATH_CAP], b[PATH_CAP];
    if (opennmsmodem_winsys_wide(from, a, PATH_CAP) != 0 || opennmsmodem_winsys_wide(to, b, PATH_CAP) != 0) {
        errno = EINVAL;
        return -1;
    }
    if (!MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING)) {
        errno = errno_of(GetLastError());
        return -1;
    }
    return 0;
}
