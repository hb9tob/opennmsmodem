/**
 * @file opennmsmodem_port_audio.h
 * @brief Audio porting layer: the contract between the modem program and the audio hardware of one platform.
 *
 * The modem needs two things from a platform: a stream of receive samples and a place to send transmit samples. This
 * header is the whole contract. It names no operating system, no sound API and no library: only C11 and the standard
 * library headers <stdbool.h>, <stddef.h>, <stdint.h> and <math.h> are used, so a port can be written for a desktop
 * system, a real-time kernel or a bare-metal microcontroller with an ADC and a DAC.
 *
 * @par Concepts
 * - **Sample format.** The program always works on mono, 48 kHz, `double` samples in the range -1.0 to +1.0
 *   (OPENNMSMODEM_AUDIO_RATE). A port converts to and from whatever its hardware needs (16-bit integers, 24-bit words,
 *   floats, several channels, another rate). opennmsmodem_audio_quantize() does the usual float to 16-bit conversion.
 * - **Block.** The program moves audio in blocks of OPENNMSMODEM_AUDIO_BLOCK samples (10 ms). The receive source is the
 *   clock of the program: a read returns when the next block is available, so the loop runs at the speed of the sound
 *   hardware and no other timer is needed.
 * - **Source and sink.** A receive source (opennmsmodem_source) and a transmit sink (opennmsmodem_sink) are objects
 *   with a table of function pointers. A port allocates them in its open function and the program releases them
 *   through the `free` entry.
 * - **Driver.** A driver (opennmsmodem_audio_driver) is a named way to reach audio on the platform ("alsa", "pulse",
 *   "adc", ...). A port can offer several. The user chooses one with --audio.
 * - **Host.** The program passes a small table of services to the port (opennmsmodem_audio_host): at present the log.
 *   A port never writes to the console itself.
 *
 * @par What a port has to provide
 * A port is a directory `port/audio/<name>/` with a CMakeLists.txt that defines the library target
 * `opennmsmodem_port_audio` and implements these functions:
 * - opennmsmodem_port_audio_init()
 * - opennmsmodem_port_audio_drivers()
 * - opennmsmodem_port_audio_clock_ns()
 * - opennmsmodem_port_audio_sleep_until_ns()
 * - opennmsmodem_recorder_open(), opennmsmodem_recorder_push() and opennmsmodem_recorder_close()
 *
 * `port/audio/linux` is the complete implementation (ALSA and PulseAudio / PipeWire). `port/audio/example` is a small,
 * fully commented skeleton to copy when starting a new port; it builds and runs as it is (a loop-back driver without
 * any hardware). The platform independent part (the null driver, the driver selection and the quantiser) is in
 * mainmodem/audio.c and is shared by every port.
 *
 * @par Threading
 * The program calls the open, read, write, timing and free entries of one source or sink from one thread (the audio
 * loop). The `log` entry of the host table may be called from any thread. A port may start threads of its own. The
 * recorder functions are called from the audio loop and the recorder may use a thread of its own.
 *
 * @par Real-time behaviour
 * read() and write() run in the audio loop. They should not allocate, take unbounded locks or write to files. Memory
 * is allocated in open() only, and a port for a small target may use static storage there.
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

#ifndef OPENNMSMODEM_PORT_AUDIO_H
#define OPENNMSMODEM_PORT_AUDIO_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OPENNMSMODEM_AUDIO_RATE 48000      ///< Sample rate of every source and sink, Hz.
#define OPENNMSMODEM_AUDIO_BLOCK 480       ///< Samples in one block (10 ms at OPENNMSMODEM_AUDIO_RATE).
#define OPENNMSMODEM_AUDIO_TIMEOUT_MS 1000 ///< Longest time a read or write may wait for the hardware before it reports an error.
#define OPENNMSMODEM_AUDIO_ERR 256         ///< Size of the error message buffers of this API, bytes (the terminating NUL included).

/**
 * @brief Converts a sample to 16-bit.
 *
 * Rounds to the nearest integer, saturates at the limits of int16_t and maps NaN to 0.
 *
 * @param v Sample, nominally -1.0 to +1.0 (full scale is 1.0).
 * @return The sample as a signed 16-bit value.
 */
static inline int16_t opennmsmodem_audio_quantize(double v) {
    double r = round(v * 32768.0);
    if (!(r == r))
        return 0;
    if (r > 32767.0)
        return 32767;
    if (r < -32768.0)
        return -32768;
    return (int16_t) r;
}

/**
 * @brief Limits a value to a range.
 * @param v Value.
 * @param lo Lower limit.
 * @param hi Upper limit.
 * @return @p v limited to @p lo .. @p hi.
 */
static inline double opennmsmodem_audio_clamp(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/** @brief Severity of a message passed to opennmsmodem_audio_host::log. */
typedef enum {
    OPENNMSMODEM_AUDIO_LOG_INFO, ///< Progress or configuration, shown unless the program runs quiet (for example the stream format that was opened).
    OPENNMSMODEM_AUDIO_LOG_SAY   ///< Something the operator should always see (for example an overrun that was recovered).
} opennmsmodem_audio_log_level;

/**
 * @brief Services the program offers to a port.
 *
 * The table is passed to opennmsmodem_port_audio_init() once and stays valid for the life of the program.
 */
typedef struct {
    /**
     * @brief Writes one message to the console and the log file of the program.
     *
     * Thread-safe and never blocks for long. The program adds the program name and the time stamp.
     *
     * @param level Severity.
     * @param msg Message without a trailing newline.
     */
    void (*log)(opennmsmodem_audio_log_level level, const char *msg);
} opennmsmodem_audio_host;

struct opennmsmodem_source;
struct opennmsmodem_sink;

/** @brief Operations of a receive source. Every entry is required unless stated otherwise. */
typedef struct {
    /**
     * @brief Reads samples, waiting until all of them have arrived.
     *
     * The wait paces the audio loop, so a source returns after about n / OPENNMSMODEM_AUDIO_RATE seconds of real time.
     *
     * @param s Source.
     * @param x Receives @p n samples, -1.0 to +1.0.
     * @param n Number of samples, at most OPENNMSMODEM_AUDIO_BLOCK.
     * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
     * @return False when the stream failed or nothing arrived within OPENNMSMODEM_AUDIO_TIMEOUT_MS; the program stops.
     */
    bool (*read)(struct opennmsmodem_source *s, double *x, size_t n, char *err);
    /**
     * @brief Samples that arrived and have not been read yet.
     * @param s Source.
     * @return Number of samples, or -1 when the port cannot tell.
     */
    long (*backlog)(struct opennmsmodem_source *s);
    /**
     * @brief Capture delay: from the antenna to the moment a sample can be read (the device side only).
     * @param s Source.
     * @return Delay in samples at OPENNMSMODEM_AUDIO_RATE, or -1 when unknown.
     */
    long (*lag)(struct opennmsmodem_source *s);
    /**
     * @brief Closes the stream and releases the source.
     * @param s Source, not used afterwards.
     */
    void (*free)(struct opennmsmodem_source *s);
} opennmsmodem_source_ops;

/** @brief Receive source: an object whose first member is a pointer to its operations. */
typedef struct opennmsmodem_source {
    const opennmsmodem_source_ops *ops; ///< Operations. A port embeds this structure as the first member of its own object.
} opennmsmodem_source;

/** @brief Operations of a transmit sink. `write`, `latency` and `free` are required, the rest optional (NULL). */
typedef struct {
    /**
     * @brief Writes one block of samples.
     *
     * The program calls it once per block while it also reads one block, so a sink that has nothing to play must still
     * accept silence. When @p keyed is false the samples are silence; a port may then keep its queue short instead of
     * playing them.
     *
     * @param s Sink.
     * @param x Samples, -1.0 to +1.0.
     * @param n Number of samples, at most OPENNMSMODEM_AUDIO_BLOCK.
     * @param keyed The transmitter is keyed during this block.
     * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
     * @return False when the stream failed; the program stops.
     */
    bool (*write)(struct opennmsmodem_sink *s, const double *x, size_t n, bool keyed, char *err);
    /**
     * @brief Delay from a sample passed to write() to the antenna.
     * @param s Sink.
     * @return Delay in samples at OPENNMSMODEM_AUDIO_RATE.
     */
    long (*latency)(struct opennmsmodem_sink *s);
    /**
     * @brief Closes the stream, turns the transmitter off and releases the sink.
     * @param s Sink, not used afterwards.
     */
    void (*free)(struct opennmsmodem_sink *s);
    /**
     * @brief Follows a change of the drive level (optional, NULL when the sink does not need it).
     *
     * Called from the audio loop whenever the station drive level changes (start-up value, DRIVELEVEL, TUNE). The
     * samples already carry the level; a port with a hardware level control (a transceiver gain) uses this call to
     * follow it.
     *
     * @param s Sink.
     * @param drive_db Drive level in dB (0 or negative).
     */
    void (*set_drive)(struct opennmsmodem_sink *s, double drive_db);
    /**
     * @brief Keying timing of a transmitter keyed by its own sample stream (optional, NULL for a sink keyed by a PTT or by VOX).
     *
     * The values must come from settings read when the sink was opened: the function is called from the audio loop
     * and makes no device calls.
     *
     * @param s Sink.
     * @param rx_lag Capture lag of the receive path in samples (to size the receive guard).
     * @param guard Receives the samples after a burst has left the antenna during which nothing can be received.
     * @param rekey Receives the samples from the end of a rendered burst until the transmitter can be keyed again.
     */
    void (*timing)(struct opennmsmodem_sink *s, long rx_lag, long *guard, long *rekey);
} opennmsmodem_sink_ops;

/** @brief Transmit sink: an object whose first member is a pointer to its operations. */
typedef struct opennmsmodem_sink {
    const opennmsmodem_sink_ops *ops; ///< Operations. A port embeds this structure as the first member of its own object.
} opennmsmodem_sink;

/** @brief What the user asked for with --capture, --playback, --radio and --tx-buffer-ms. */
typedef struct {
    const char *capture;  ///< Capture device, in the naming of the driver. Not NULL.
    const char *playback; ///< Playback device, or NULL when only a source is wanted (no sink is created then).
    bool radio; ///< Transmitting into a real radio is allowed (--radio). A driver refuses a playback path that could reach another device by accident when it
                ///< is false.
    unsigned tx_buffer_ms; ///< Playback queue kept ahead of the device, ms (30 to 500). A driver without a queue ignores it.
} opennmsmodem_audio_params;

/**
 * @brief Receives one device name from opennmsmodem_audio_driver::list.
 * @param ctx Pointer given to list.
 * @param name Device name exactly as --capture or --playback expects it.
 * @param desc Human readable description, or NULL.
 */
typedef void (*opennmsmodem_audio_list_fn)(void *ctx, const char *name, const char *desc);

/** @brief One way to reach audio on a platform. */
typedef struct {
    const char *name;    ///< Name given to --audio: lower case letters, digits and '-'. "null" is reserved for the driver of mainmodem/audio.c.
    const char *summary; ///< One-line description for --help.
    /**
     * @brief Lists the devices of one direction (optional, NULL when the driver cannot enumerate).
     * @param capture True for capture devices, false for playback devices.
     * @param emit Called once per device.
     * @param ctx Passed to @p emit.
     * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
     * @return False when the devices cannot be listed.
     */
    bool (*list)(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, char *err);
    /**
     * @brief Opens the receive source and, when asked, the transmit sink.
     *
     * Opens the streams at 48 kHz mono (or converts), refuses names that are unsafe with @p p->radio, and leaves
     * nothing open on failure.
     *
     * @param p What the user asked for.
     * @param src Receives the source.
     * @param sink Receives the sink, or NULL when @p p->playback is NULL.
     * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
     * @return False on error.
     */
    bool (*open)(const opennmsmodem_audio_params *p, opennmsmodem_source **src, opennmsmodem_sink **sink, char *err);
} opennmsmodem_audio_driver;

/**
 * @brief Hands the host services to the port. Called once, before any other function of the port.
 * @param host Services; the table stays valid for the life of the program.
 */
void opennmsmodem_port_audio_init(const opennmsmodem_audio_host *host);

/**
 * @brief The drivers of the port.
 * @param list Receives the array of driver pointers, which stays valid for the life of the program. The first driver is
 *        the default of --audio.
 * @return Number of drivers, 0 when the port only offers what mainmodem/audio.c provides (the "null" driver).
 */
size_t opennmsmodem_port_audio_drivers(const opennmsmodem_audio_driver *const **list);

/**
 * @brief A monotonic clock.
 *
 * It never steps backwards or follows the wall clock. The "null" driver paces itself with it.
 *
 * @return Nanoseconds since an arbitrary start.
 */
uint64_t opennmsmodem_port_audio_clock_ns(void);

/**
 * @brief Sleeps until the monotonic clock reaches a time.
 * @param t Time in the units of opennmsmodem_port_audio_clock_ns(). Returns at once when it has passed.
 */
void opennmsmodem_port_audio_sleep_until_ns(uint64_t t);

/** @brief Capture recorder: writes receive samples, transmit samples and the keying state to a 3-channel WAV file. */
typedef struct opennmsmodem_recorder opennmsmodem_recorder;

#define OPENNMSMODEM_REC_KEYED 1      ///< Recorder flag: the transmitter is keyed.
#define OPENNMSMODEM_REC_FORCED_OFF 2 ///< Recorder flag: the transmitter was forced off.
#define OPENNMSMODEM_REC_TUNING 4     ///< Recorder flag: a tuning tone is being sent.

/**
 * @brief Opens a capture file.
 *
 * The file has 3 channels at OPENNMSMODEM_AUDIO_RATE, 16-bit: the receive samples, the transmit samples and a control
 * channel that holds the flags of opennmsmodem_recorder_push() in the high byte. A port that has no file system
 * returns NULL with a message.
 *
 * @param path File name.
 * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
 * @return The recorder, or NULL on error.
 */
opennmsmodem_recorder *opennmsmodem_recorder_open(const char *path, char *err);

/**
 * @brief Records one block. Called from the audio loop, so it must not block.
 * @param r Recorder.
 * @param rx Receive samples.
 * @param tx Transmit samples.
 * @param n Number of samples, at most OPENNMSMODEM_AUDIO_BLOCK.
 * @param flags OPENNMSMODEM_REC_KEYED, OPENNMSMODEM_REC_FORCED_OFF and OPENNMSMODEM_REC_TUNING, or'ed.
 */
void opennmsmodem_recorder_push(opennmsmodem_recorder *r, const double *rx, const double *tx, size_t n, uint8_t flags);

/**
 * @brief Finishes the file and releases the recorder.
 * @param r Recorder, or NULL (nothing happens).
 */
void opennmsmodem_recorder_close(opennmsmodem_recorder *r);

#endif // OPENNMSMODEM_PORT_AUDIO_H
