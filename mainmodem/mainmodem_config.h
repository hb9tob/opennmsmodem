/**
 * @file mainmodem_config.h
 * @brief Build configuration of the modem: which modems are compiled.
 *
 * Each option is 1 (compiled) or 0 (left out of the build). At least one of USE_MODEM_HF and USE_MODEM_FM must be 1. The
 * build system reads the values of this file and passes them to every library and program, and a value given on the command
 * line (cmake -DUSE_MODEM_FM=0) takes precedence over the file. The sources, tables and generators of an option that is 0
 * are not compiled, so the program contains only what is selected. The program reports the selection with --features, and the
 * GUI and the tests adapt to it.
 *
 *  - USE_MODEM_HF: the VARA HF modem.
 *  - USE_MODEM_FM: the VARA FM modem.
 *  - USE_GUI: the functions that serve an external GUI (the NMSGUI command, the METER, SPECTRUM, CONST, TXCONST and IND lines,
 *    and the data behind them). With 0 the program is a stand-alone service with nothing for a GUI; the VARA host protocol
 *    is unchanged. The GUI program in gui/ needs a build with 1.
 *  - VERSION_RESPONSE_HF: the complete line the HF modem answers to the VERSION command, "VERSION VARA HF v4.9.3" by default.
 *  - VERSION_RESPONSE_FM: the complete line the FM modem answers to the VERSION command, "VERSION VARA FM v4.4.3" by default.
 *
 * Both are whole answer strings, not version numbers: write the text exactly as it must reach the host. The option
 * --emulate-version replaces the answer at run time. A value given on the command line must be a quoted string, e.g.
 * -DVERSION_RESPONSE_HF='"VERSION VARA HF v4.9.3"'.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef MAINMODEM_MAINMODEM_CONFIG_H
#define MAINMODEM_MAINMODEM_CONFIG_H

#ifndef USE_MODEM_HF
/** @brief 1 to build the VARA HF modem, 0 to leave it out (default 1). At least one of USE_MODEM_HF and USE_MODEM_FM must be 1. */
#define USE_MODEM_HF 1
#endif

#ifndef USE_MODEM_FM
/** @brief 1 to build the VARA FM modem, 0 to leave it out (default 1). At least one of USE_MODEM_HF and USE_MODEM_FM must be 1. */
#define USE_MODEM_FM 1
#endif

#ifndef USE_GUI
/** @brief 1 to build the functions that serve an external GUI, 0 for a stand-alone service with nothing for a GUI (default 1). */
#define USE_GUI 1
#endif

#ifndef VERSION_RESPONSE_HF
/** @brief Complete line the HF modem answers to the VERSION command (a quoted string, default "VERSION VARA HF v4.9.3"). */
#define VERSION_RESPONSE_HF "VERSION VARA HF v4.9.3"
#endif

#ifndef VERSION_RESPONSE_FM
/** @brief Complete line the FM modem answers to the VERSION command (a quoted string, default "VERSION VARA FM v4.4.3"). */
#define VERSION_RESPONSE_FM "VERSION VARA FM v4.4.3"
#endif

#include "modem_features.h"

#endif // MAINMODEM_MAINMODEM_CONFIG_H
