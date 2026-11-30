/**
 * @file opennmsmodem_port_system.h
 * @brief System port: everything opennmsmodem needs from the operating system besides audio and network.
 *
 * The contract uses only C11 types (plus pthread_t, because the libraries create their threads with the pthread API; on
 * a system without it a pthread layer such as winpthreads is expected). A port is a directory port/system/<name>/ whose
 * CMakeLists.txt defines the library target opennmsmodem_port_system. The program and the libraries call only the
 * functions declared here for:
 *  - clocks and calendar conversion,
 *  - process scheduling (real-time priority, CPU pinning, locked memory),
 *  - interruption (stop requests, the shutdown watchdog and fatal-error handling),
 *  - the single-instance lock of --pidfile and the parent-process watch of --exit-with-parent,
 *  - the identity of the account that runs the program and of the accounts allowed on the host ports,
 *  - opening log and record files safely and replacing a file,
 *  - the release helper, a companion process that runs the transmitter release tool after the program is gone.
 *
 * @par Calling contexts
 * Unless a function says otherwise it is called from normal (thread) context. Functions documented as "safe in a
 * handler" may be called from the handler contexts of opennmsmodem_system_handlers (a POSIX signal handler, or the
 * console-control thread of another system): they must not allocate memory, take locks that normal code can hold, or
 * call stdio.
 *
 * @par Memory
 * A port does not use dynamic allocation from the allocator of the program; static storage and the operating system
 * are used instead, so the libraries that call it keep their no-allocation rule.
 *
 * @par Error text
 * Functions that can fail in a way the user must read fill a caller buffer with one line of text (no trailing newline)
 * that names the operating-system reason.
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

#ifndef OPENNMSMODEM_PORT_SYSTEM_H
#define OPENNMSMODEM_PORT_SYSTEM_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Prepares the port. Called once at the start of the program, before any other function of this header; calling it
 *        again does nothing.
 *
 * The port records here what it needs later, for example the process that started the program (see
 * opennmsmodem_system_parent_watch()) and, where the console needs it, the output code page.
 */
void opennmsmodem_system_init(void);

/** @name Clocks and calendar */
/** @{ */

/**
 * @brief Monotonic time in nanoseconds since an arbitrary start; never goes back and is not changed by clock steps.
 * @return Nanoseconds.
 */
int64_t opennmsmodem_system_mono_ns(void);

/**
 * @brief CPU time used by the process (all threads, user and system), in seconds.
 * @return Seconds of CPU time.
 */
double opennmsmodem_system_cpu_seconds(void);

/**
 * @brief Current wall-clock time as seconds and microseconds since 1970-01-01T00:00:00Z.
 * @param[out] sec Whole seconds.
 * @param[out] usec Microseconds, 0 to 999999.
 */
void opennmsmodem_system_wall(int64_t *sec, int32_t *usec);

/**
 * @brief Splits a time into UTC calendar fields.
 * @param sec Seconds since 1970-01-01T00:00:00Z.
 * @param[out] out Broken-down time.
 * @return True on success.
 */
bool opennmsmodem_system_gmtime(int64_t sec, struct tm *out);

/** @} */

/** @name Process information */
/** @{ */

/**
 * @brief Number of processors this process may run on.
 * @return At least 1.
 */
int opennmsmodem_system_cores(void);

/**
 * @brief Identifier of this process, for diagnostics and for seeding.
 * @return Process identifier.
 */
unsigned long opennmsmodem_system_pid(void);

/**
 * @brief Tells whether the program runs with the highest privileges of the system (root, Administrator).
 * @return True when privileged.
 */
bool opennmsmodem_system_privileged(void);

/**
 * @brief Account that the host ports accept besides the privileged account and the account of the process.
 *
 * It is the account of the person who started the program: the real account, or the account that raised the privileges
 * (for example through sudo) when the process is privileged.
 *
 * @return Non-negative account number, in the numbering the network port uses for allowed_account.
 */
long opennmsmodem_system_default_host_account(void);

/**
 * @brief Tells whether a path is absolute for this system.
 * @param path Path.
 * @return True when absolute.
 */
bool opennmsmodem_system_path_absolute(const char *path);

/**
 * @brief Finds the configuration file of the person who runs the program.
 *
 * Returns false for a privileged process: the places searched are controlled by the invoking person.
 *
 * @param[out] path Receives the path of an existing file.
 * @param cap Capacity of path.
 * @return True when a file was found.
 */
bool opennmsmodem_system_config_path(char *path, size_t cap);

/** @} */

/** @name Scheduling */
/** @{ */

/**
 * @brief Restricts the process to one processor.
 * @param cpu Zero-based processor number.
 * @param[out] err Receives the reason on failure.
 * @param cap Capacity of err.
 * @return 0 on success, -1 on failure.
 */
int opennmsmodem_system_set_cpu(int cpu, char *err, size_t cap);

/**
 * @brief Gives the calling thread real-time scheduling.
 * @param priority Priority from 1 (lowest) to 99 (highest); the port maps it onto the scale of the system.
 * @param[out] err Receives the reason on failure.
 * @param cap Capacity of err.
 * @return 0 on success, -1 on failure.
 */
int opennmsmodem_system_set_rt_priority(int priority, char *err, size_t cap);

/**
 * @brief Gives another thread real-time scheduling, or restores normal scheduling.
 * @param th Thread created by the program.
 * @param priority Same scale as opennmsmodem_system_set_rt_priority(); 0 restores normal scheduling.
 * @return 0 on success, -1 on failure.
 */
int opennmsmodem_system_thread_rt_priority(pthread_t th, int priority);

/**
 * @brief Keeps the memory of the process in RAM, so the audio loop never waits for a page.
 * @param[out] note Receives a warning when the memory is only partly locked, or the reason on failure.
 * @param cap Capacity of note.
 * @return 0 when everything is locked, 1 when only the memory in use now is locked (note says why), -1 on failure.
 */
int opennmsmodem_system_lock_memory(char *note, size_t cap);

/** @} */

/** @name Interruption */
/** @{ */

/**
 * @brief Handlers that run when the program is asked to stop or fails. All three run in handler context (see the
 *        header description) and must be safe in a handler.
 */
typedef struct {
    /**
     * @brief Called for every stop request (interrupt or termination from the system); it decides whether it is the first.
     */
    void (*stop)(void);
    /**
     * @brief Called when the watchdog armed by opennmsmodem_system_watchdog() expires; the port ends the process (status 130)
     * right after it returns.
     */
    void (*watchdog)(void);
    /**
     * @brief Called on a fatal error (invalid memory access, abort, arithmetic fault).
     *
     * The port then writes the cause and a call trace to the error output and ends the process the way the error would have
     * ended it (core dump where the system has one).
     *
     * @param cause Name of the cause, such as "SIGSEGV".
     */
    void (*fatal)(const char *cause);
} opennmsmodem_system_handlers;

/**
 * @brief Installs the handlers of the interruption events.
 *
 * Stop requests are the interrupt, termination and hang-up events of the system (SIGINT, SIGTERM, SIGHUP, SIGQUIT, or
 * the console control events). A write to a broken connection must not end the process. A fatal handler runs on a stack
 * of its own where the system allows it, so it also works after a stack overflow.
 *
 * @param h Handlers; the structure is copied.
 */
void opennmsmodem_system_trap(const opennmsmodem_system_handlers *h);

/**
 * @brief Arms the shutdown watchdog: after the given time opennmsmodem_system_handlers::watchdog runs and the process
 *        ends. Arming it again restarts the time.
 * @param seconds Seconds until it expires; 0 disarms it.
 */
void opennmsmodem_system_watchdog(unsigned seconds);

/**
 * @brief Asks the program to stop the way an interrupt from the user does (calls the stop handler).
 */
void opennmsmodem_system_request_stop(void);

/**
 * @brief Writes bytes to the error output without buffering. Safe in a handler.
 * @param text Bytes to write.
 * @param len Number of bytes.
 */
void opennmsmodem_system_write_stderr(const char *text, size_t len);

/** @} */

/** @name Single instance and parent watch */
/** @{ */

/**
 * @brief Takes the single-instance lock named by a file and writes the process identifier to it (--pidfile).
 *
 * The lock is held until opennmsmodem_system_instance_release() or the end of the process, whatever way it ends, so a
 * file left by a dead instance does not block the next one. A second instance that names the same file gets 1 and the
 * file of the first is neither changed nor removed. The file is never reached through a link, and a file that is not a
 * plain file is refused.
 *
 * @param path File name.
 * @param[out] err Receives the reason when -1 is returned.
 * @param cap Capacity of err.
 * @return 0 when the lock is held, 1 when another instance holds it, -1 on any other failure.
 */
int opennmsmodem_system_instance_lock(const char *path, char *err, size_t cap);

/**
 * @brief Removes the file of the lock (only if it is still the file this process locked and still holds this process
 *        identifier) and drops the lock. Safe in a handler; does nothing when no lock is held. The port also calls it
 *        when the program exits normally.
 */
void opennmsmodem_system_instance_release(void);

/**
 * @brief Starts watching the process that started the program (--exit-with-parent).
 *
 * Where the system can notify the program when its parent ends, the port requests it and the notification arrives as a
 * stop request; opennmsmodem_system_parent_alive() answers in any case.
 *
 * @param[out] warn Receives a warning when the notification could not be requested (the polling still works); empty
 *        otherwise.
 * @param cap Capacity of warn.
 * @return True when the parent is still running.
 */
bool opennmsmodem_system_parent_watch(char *warn, size_t cap);

/**
 * @brief Tells whether the process that started the program is still the parent of this process.
 *
 * Cheap enough to be called on every block of the audio loop. Before opennmsmodem_system_parent_watch() the answer is
 * always true.
 *
 * @return False once the parent has ended.
 */
bool opennmsmodem_system_parent_alive(void);

/** @} */

/** @name Files */
/** @{ */

/** @brief How opennmsmodem_system_fopen_private() opens a file. */
typedef enum {
    OPENNMSMODEM_SYSTEM_FILE_APPEND,   ///< Append, create when missing, readable by the owner and the owner's group.
    OPENNMSMODEM_SYSTEM_FILE_TRUNCATE, ///< Empty the file, create when missing, readable by the owner only.
    OPENNMSMODEM_SYSTEM_FILE_SHARED,   ///< Empty the file, create when missing, readable by everyone (a recording meant to be opened by other programs).
} opennmsmodem_system_file_mode;

/**
 * @brief Opens a file for writing without following a link in the last path component and without letting child
 *        processes inherit it.
 * @param path File name.
 * @param mode Open mode.
 * @param[out] size When not NULL, receives the length of the file when it was opened.
 * @return Stream opened for writing, or NULL with errno set; errno is ELOOP when the name is a link.
 */
FILE *opennmsmodem_system_fopen_private(const char *path, opennmsmodem_system_file_mode mode, long long *size);

/**
 * @brief Tells whether a path is a link or cannot be examined. A path that does not exist is acceptable.
 * @param path Path.
 * @return True when it is a link, or when examining it failed for a reason other than the path not existing.
 */
bool opennmsmodem_system_is_link(const char *path);

/**
 * @brief Renames a file, replacing the target when it exists.
 * @param from Existing file.
 * @param to New name.
 * @return 0 on success, -1 with errno set.
 */
int opennmsmodem_system_replace(const char *from, const char *to);

/** @} */

/** @name Release helper */
/** @{ */

/**
 * @brief Starts the release helper for a tool.
 *
 * The helper is a companion process created in advance, because a handler cannot create a process safely. When the
 * program asks for it (opennmsmodem_system_helper_request()) the helper waits until the program has ended and runs the
 * tool once. When the program ends normally the helper ends without running anything. A helper started earlier is
 * stopped first, so the newest tool is the one that runs. Must be called from normal context.
 *
 * @param tool Absolute path of the tool, shorter than 4096 bytes. NULL or an empty string stops the helper without
 *        starting another.
 * @return 0 when the helper runs (or none is wanted), -1 otherwise, with errno set (EINVAL for a path that is not
 *         absolute).
 */
int opennmsmodem_system_helper_start(const char *tool);

/**
 * @brief Stops the helper without running its tool and collects its process. Does nothing when no helper runs.
 *
 * After a request has been made the helper is not waited for: it first waits for the program to end and then runs the
 * tool.
 */
void opennmsmodem_system_helper_stop(void);

/**
 * @brief Asks the helper to run its tool once this program has ended. Safe in a handler and preserves the error code of
 *        the system. Without a helper it does nothing.
 */
void opennmsmodem_system_helper_request(void);

/** @} */

#ifdef __cplusplus
}
#endif

#endif // OPENNMSMODEM_PORT_SYSTEM_H
