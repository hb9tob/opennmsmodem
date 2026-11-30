/**
 * @file modem_features.h
 * @brief Compile-time selection of the modems that are built, and its run-time report.
 *
 * The build defines USE_MODEM_HF and USE_MODEM_FM, each as 0 or 1 (the build system takes them from
 * mainmodem/mainmodem_config.h or from the command line). Any non-empty subset can be built:
 *
 *  - USE_MODEM_HF: the VARA HF modem.
 *  - USE_MODEM_FM: the VARA FM modem.
 *
 * The build also defines USE_GUI as 0 or 1 (default 1 when it is not defined). With 0 the program is a stand-alone service:
 * everything that exists only to feed an external GUI is left out of the build: the NMSGUI command, the METER, SPECTRUM,
 * CONST, TXCONST and IND lines, the received and transmitted constellation symbols, the level meter and the spectrum
 * analysers. The host protocol that VARA itself speaks is not affected.
 *
 * The sources, tables and generators of a modem that is not selected are not compiled at all. The macros OPENNMSMODEM_HAVE_*
 * below are the 0 / 1 values every module tests with \#if.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef LIBMODEMCOMMON_MODEM_FEATURES_H
#define LIBMODEMCOMMON_MODEM_FEATURES_H

#ifndef USE_GUI
/** @brief 1 when the functions that serve an external GUI are built; defaults to 1 when the build does not set it. */
#define USE_GUI 1
#endif

#if !defined(USE_MODEM_HF) || !defined(USE_MODEM_FM)
#error "USE_MODEM_HF and USE_MODEM_FM must be defined as 0 or 1 (see mainmodem/mainmodem_config.h)"
#endif

#define OPENNMSMODEM_HAVE_HF (USE_MODEM_HF ? 1 : 0) ///< 1 when the HF modem is built.
#define OPENNMSMODEM_HAVE_FM (USE_MODEM_FM ? 1 : 0) ///< 1 when the FM modem is built.

#define OPENNMSMODEM_HAVE_GUI (USE_GUI ? 1 : 0) ///< 1 when the functions that serve an external GUI are built.

#if !OPENNMSMODEM_HAVE_HF && !OPENNMSMODEM_HAVE_FM
#error "At least one of USE_MODEM_HF and USE_MODEM_FM must be 1"
#endif

#define OPENNMSMODEM_FEATURE_HF 1u ///< Bit of opennmsmodem_features(): HF modem.
#define OPENNMSMODEM_FEATURE_FM 2u ///< Bit of opennmsmodem_features(): FM modem.

/**
 * @brief Modems this build contains.
 * @return Bit mask of OPENNMSMODEM_FEATURE_HF and OPENNMSMODEM_FEATURE_FM.
 */
unsigned opennmsmodem_features(void);

/**
 * @brief Text form of the modems this build contains.
 * @return Names of the compiled modems separated by commas, in the order hf, fm ("hf", "fm" or "hf,fm"). The string is constant.
 */
const char *opennmsmodem_features_text(void);

#endif // LIBMODEMCOMMON_MODEM_FEATURES_H
