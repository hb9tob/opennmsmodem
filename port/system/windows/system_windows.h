/**
 * @file system_windows.h
 * @brief Internal declarations shared by the files of the Windows system port.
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

#ifndef OPENNMSMODEM_SYSTEM_WINDOWS_H
#define OPENNMSMODEM_SYSTEM_WINDOWS_H

#include <stddef.h>
#include <wchar.h>

/**
 * @brief Converts a UTF-8 string to UTF-16.
 * @param utf8 Zero-terminated UTF-8 text.
 * @param[out] out Receives the zero-terminated UTF-16 text.
 * @param cap Capacity of out in wide characters.
 * @return 0 on success, -1 when the text is not valid UTF-8 or does not fit.
 */
int opennmsmodem_winsys_wide(const char *utf8, wchar_t *out, size_t cap);

/**
 * @brief Writes the system message of a Windows error code as one UTF-8 line without a trailing newline.
 * @param code Error code (GetLastError()).
 * @param[out] out Receives the text.
 * @param cap Capacity of out.
 */
void opennmsmodem_winsys_error_text(unsigned long code, char *out, size_t cap);

/**
 * @brief Runs the release helper when this process was started as one, and then ends the process; returns at once for the
 *        program itself.
 *
 * Called by opennmsmodem_system_init() before anything else, because a helper is another instance of this executable that
 * the environment marks as a helper.
 */
void opennmsmodem_winsys_helper_main(void);

#endif // OPENNMSMODEM_SYSTEM_WINDOWS_H
