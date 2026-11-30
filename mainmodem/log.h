/**
 * @file log.h
 * @brief Console and log-file output.
 *
 * After opennmsmodem_log_init() every line is queued (with its time stamp) for a logger thread that writes stderr and the log
 * file, so no caller, the real-time audio loop included, ever blocks on a slow terminal, pipe or disk. When the queue is
 * full the line is dropped and the count of dropped lines is reported later. Before opennmsmodem_log_init() and after
 * opennmsmodem_log_close() lines are written directly by the caller.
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

#ifndef MAINMODEM_LOG_H
#define MAINMODEM_LOG_H

#include <stdbool.h>

#include "opennmsmodem_common.h"

/** @brief Size at which the log file is renamed to "<file>.1" and a new file is started, bytes. */
#define OPENNMSMODEM_LOG_MAX_BYTES (64LL * 1024 * 1024)

/**
 * @brief Sets the program name and the quiet flag, routes host server messages to the log and starts the logger
 * thread.
 *
 * Must be called by the main thread before it starts any other thread.
 *
 * @param name Program name prefixed to messages.
 * @param quiet Suppress informational console messages.
 */
void opennmsmodem_log_init(const char *name, bool quiet);

/**
 * @brief Writes every queued line, stops the logger thread and closes the log file.
 */
void opennmsmodem_log_close(void);

/**
 * @brief Appends every line to a log file with a UTC time stamp.
 *
 * The file is created if it does not exist (mode 0640 before the umask, because the log holds the addresses of the
 * clients) and is opened with O_NOFOLLOW and O_CLOEXEC:
 * if the last component of @p path is a symbolic link, even a dangling one, the call fails with ELOOP and nothing is
 * created or written through the link.
 *
 * The file is kept below OPENNMSMODEM_LOG_MAX_BYTES: when it reaches that size it is renamed to "<path>.1" (replacing an older
 * one) and a new file is started. Before the rename, lstat() must show that neither "<path>" nor "<path>.1" is a
 * symbolic link (a missing "<path>.1" is fine). If one is, or cannot be examined, nothing is renamed, an error line is
 * written to stderr and logging to the file stops, while console output continues. Logging to the file stops in the same
 * way when the rename itself fails (for example with EACCES), so the file never grows past OPENNMSMODEM_LOG_MAX_BYTES. The new file
 * is opened with the same flags as above.
 *
 * @param path File.
 * @return False on error (errno set; ELOOP when @p path is a symbolic link).
 */
bool opennmsmodem_log_open(const char *path);

/**
 * @brief Whether a log file is open.
 * @return True when opennmsmodem_log_open() has opened a log file, false when messages only go to the console.
 */
bool opennmsmodem_log_to_file(void);

/**
 * @brief Writes a line to the console (when asked) and to the log file.
 * @param console Also print to stderr.
 * @param fmt printf format.
 */
void opennmsmodem_log_line(bool console, const char *fmt, ...) OPENNMSMODEM_PRINTF(2, 3);

/**
 * @brief Writes "name: message" to the console and the log file.
 * @param fmt printf format.
 */
void opennmsmodem_say(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2);

/**
 * @brief Like opennmsmodem_say, but not on the console in quiet mode.
 * @param fmt printf format.
 */
void opennmsmodem_info(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2);

/**
 * @brief Writes "name: message" to the log file only.
 * @param fmt printf format.
 */
void opennmsmodem_note(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2);

#endif // MAINMODEM_LOG_H
