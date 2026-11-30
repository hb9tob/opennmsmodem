/**
 * @file mem.h
 * @brief Memory provider of the opennmsmodem program.
 *
 * libmodemcommon, libmodemhf, libmodemfm and libmodemnetwork never call the C library allocator: every block they need is
 * requested through the opennmsmodem_allocator that the program installs. mainmodem is that program, so all dynamic memory of the
 * modem is created and released here, on top of the C library heap.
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

#ifndef MAINMODEM_MEM_H
#define MAINMODEM_MEM_H

/**
 * @brief Installs the memory provider of mainmodem into the libraries.
 *
 * Safe to call more than once. opennmsmodem_app_main() calls it before anything else; a test program or another program built on
 * the libraries calls it first thing in main(), before it creates any thread.
 */
void mm_mem_install(void);

#endif // MAINMODEM_MEM_H
