/**
 * @file iface.h
 * @brief Radio interfaces: the path between the modem and the radio, selected with --iface.
 *
 * The opennmsmodem program (opennmsmodem_app_main()) parses the command line and the config file, runs the station and the host ports
 * and drives one radio interface. An interface owns its command-line options, checks them together with the settings
 * every interface shares (opennmsmodem_iface_env), opens the receive source and the transmit sink, and may replace the modem
 * run by an action of its own (for example an on-air calibration).
 *
 * opennmsmodem provides the "audio" interface (iface_audio.c): the drivers of the audio port (port/audio) or null audio, the radio
 * keyed by VOX. A program built on opennmsmodem registers further interfaces by passing them to opennmsmodem_app_main();
 *
 * Every interface keeps its parsed options in a state block of opennmsmodem_iface::state_size bytes allocated by the program,
 * so the option parser can validate config file values in a scratch state without touching the real one.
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

#ifndef MAINMODEM_IFACE_H
#define MAINMODEM_IFACE_H

#include <stdbool.h>
#include <stddef.h>

#include "audio.h"

#define OPENNMSMODEM_IFACE_ERR 512 ///< Size of the error message buffers of the option checks.
#define OPENNMSMODEM_IFACE_MAX 8   ///< Most interfaces one program can register.
#define OPENNMSMODEM_IFACE_NAME 32 ///< Size of the name buffers of opennmsmodem_iface_link.

/** @brief Command-line option of an interface. */
typedef struct {
    const char *name; ///< Long option with its leading "--" (the config file key is the name without it).
    bool value;       ///< Whether the option takes a value; a switch takes none.
} opennmsmodem_iface_option;

/** @brief Settings shared by every interface, parsed by the program before the interface checks run. */
typedef struct {
    const char *audio;     ///< Audio driver: a driver of the audio port (Linux: "alsa", "pulse") or "null".
    const char *capture;   ///< Capture device, "" when not given.
    const char *playback;  ///< Playback device, "" when not given.
    unsigned tx_buffer_ms; ///< Playback queue kept ahead of the device.
    bool radio;            ///< --radio: transmitting into a real radio is allowed.
    bool ptt_vox;          ///< --ptt vox: the radio is keyed by VOX.
    bool ptt_line;         ///< --ptt with a driver that drives a PTT line (mock, a hardware driver).
    bool fm;               ///< VARA FM instead of VARA HF.
    bool fm_wide;          ///< VARA FM wide (with fm).
    double drive_db;       ///< Drive level at start-up, dB.
    int rt_priority;       ///< SCHED_FIFO priority of the audio loop, 0 for normal scheduling.
} opennmsmodem_iface_env;

/** @brief Radio path opened by an interface. */
typedef struct {
    opennmsmodem_source *src;                  ///< Receive source (owned by the program once opened).
    opennmsmodem_sink *sink;                   ///< Transmit sink (owned by the program once opened).
    bool stream_keyed;                         ///< The transmitter is keyed by the sample stream: the PTT tail applies and keying follows the air time.
    long tx_latency;                           ///< Measured transmit path latency in 48 kHz samples (without the PTT lead), -1 to use the model.
    char rx_name[OPENNMSMODEM_IFACE_NAME];     ///< Receive path in the start-up line (one word).
    char tx_name[OPENNMSMODEM_IFACE_NAME];     ///< Transmit path in the start-up line (one word).
    char tx_desc[2 * OPENNMSMODEM_IFACE_NAME]; ///< Transmitter in the radio-mode line.
} opennmsmodem_iface_link;

/** @brief Radio interface. Every function pointer is required unless stated otherwise. */
typedef struct opennmsmodem_iface {
    const char *name;                         ///< Name given to --iface.
    const char *summary;                      ///< One-line description shown by --help.
    const char *usage;                        ///< Usage lines, each starting with "opennmsmodem " and ending with a newline, or NULL.
    const char *help;                         ///< Option descriptions shown by --help (lines ending with a newline), or NULL.
    const opennmsmodem_iface_option *options; ///< Options of the interface.
    size_t noptions;                          ///< Number of options.
    size_t state_size;                        ///< Size of the state block that holds the parsed options.
    /**
     * @brief Fills a state block with the defaults.
     * @param st State block (state_size bytes, zeroed by the program).
     */
    void (*defaults)(void *st);
    /**
     * @brief Applies one option of the interface.
     * @param st State block.
     * @param k Option name, with "--".
     * @param v Value, NULL for a switch. It stays valid as long as the state block is used.
     * @param err Receives a message (OPENNMSMODEM_IFACE_ERR bytes) on failure.
     * @return False when the value is invalid.
     */
    bool (*take)(void *st, const char *k, const char *v, char *err);
    /**
     * @brief Checks the options when the interface is not the selected one.
     * @param st State block.
     * @param selected Name of the selected interface.
     * @param err Receives a message (OPENNMSMODEM_IFACE_ERR bytes) when an option of this interface was given.
     * @return False when an option of this interface was given.
     */
    bool (*check_idle)(const void *st, const char *selected, char *err);
    /**
     * @brief Checks the options of the selected interface together with the shared settings.
     * @param st State block.
     * @param e Shared settings.
     * @param err Receives a message (OPENNMSMODEM_IFACE_ERR bytes) on failure.
     * @return False when the combination is invalid.
     */
    bool (*check)(const void *st, const opennmsmodem_iface_env *e, char *err);
    /**
     * @brief Opens the radio path.
     * @param st State block.
     * @param e Shared settings.
     * @param l Receives the path; opennmsmodem_iface_link::tx_latency is -1 and the names are empty on entry.
     * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
     * @return False on error; nothing is left open then.
     */
    bool (*open)(const void *st, const opennmsmodem_iface_env *e, opennmsmodem_iface_link *l, char *err);
    /**
     * @brief Runs an action of the interface instead of the modem (optional, NULL when the interface has none).
     *
     * The program releases the source and the sink afterwards.
     *
     * @param st State block.
     * @param e Shared settings.
     * @param l Opened radio path.
     * @return Exit status of the program, or -1 to run the modem.
     */
    int (*action)(const void *st, const opennmsmodem_iface_env *e, opennmsmodem_iface_link *l);
} opennmsmodem_iface;

/** @brief The sound-card interface of opennmsmodem ("audio"). */
extern const opennmsmodem_iface opennmsmodem_iface_audio;

/**
 * @brief Runs the opennmsmodem program.
 *
 * Reads the config file and the command line, selects the interface named by --iface (the first one by default),
 * opens it and runs the modem until a signal stops it.
 *
 * @param argc Argument count of main().
 * @param argv Arguments of main().
 * @param ifaces Interfaces, the default first.
 * @param n Number of interfaces, 1 to OPENNMSMODEM_IFACE_MAX.
 * @return Exit status: 0 normal, 1 runtime error, 2 invalid options or configuration, 130 stopped by a signal.
 */
int opennmsmodem_app_main(int argc, char **argv, const opennmsmodem_iface *const *ifaces, size_t n);

/**
 * @brief Names the tool that releases the transmitter when the normal shutdown cannot run.
 *
 * The tool is handed to a release helper process, which this call starts; a fatal signal or a hung shutdown (watchdog)
 * makes the helper run the tool once the program is gone. Without a tool the program prints the hint instead.
 * Called by an interface while it opens, before the transmitter is first keyed.
 *
 * @param tool Absolute path of the tool, or NULL when there is none. A relative path is refused with a warning and treated as none.
 * @param hint What the user must do to release the transmitter by hand, or NULL
 *        when a stopped process always leaves the transmitter off.
 */
void opennmsmodem_app_set_release(const char *tool, const char *hint);

#endif // MAINMODEM_IFACE_H
