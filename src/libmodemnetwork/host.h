/**
 * @file host.h
 * @brief VARA host interface: command parser, response lines, TCP command/data ports and the KISS TCP port.
 *
 * The command port (default 8300) carries CR-terminated text commands and responses; the data port (command
 * port + 1) carries the payload. Each port accepts one client at a time: as in VARA, a port stops listening while its
 * client is attached, so further connections are refused by the TCP stack, and listens again when the client leaves. The KISS port
 * (default 8100) accepts up to ten clients and serves KISS port 0 only. A client on the same host is served only when its
 * account is the privileged one, the account opennmsmodem runs as, or the one set with opennmsmodem_host_set_allowed_uid()
 * (the check belongs to the network port, and a platform without accounts has none); clients on other hosts are not
 * checked.
 *
 * The servers reach the network through the network port (port/network/opennmsmodem_port_network.h) and create no thread:
 * every function of this API polls the port first (accepts a client, reads what arrived, writes what is queued) and then
 * does its work, so all of them must be called from the one thread that runs the modem. None of them blocks.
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

#ifndef LIBMODEMNETWORK_HOST_H
#define LIBMODEMNETWORK_HOST_H

#include "arq_core.h"

#define OPENNMSMODEM_HOST_MAX_LINE 1024         ///< Longest command line accepted.
#define OPENNMSMODEM_HOST_DATA_CHUNK 65536      ///< Read size of the data port.
#define OPENNMSMODEM_HOST_INPUT_QUEUE 64        ///< Input queue capacity.
#define OPENNMSMODEM_HOST_QUEUE_BYTES (4 << 20) ///< Output bytes a client may lag behind before it is closed.
#define OPENNMSMODEM_DRIVE_MIN_DB (-30.0)       ///< Lowest drive level.
#define OPENNMSMODEM_KISS_DEFAULT_PORT 8100     ///< Default KISS port.
#define OPENNMSMODEM_KISS_MAX_CLIENTS 10        ///< KISS clients.
#define OPENNMSMODEM_KISS_FEND 0xC0             ///< KISS frame end.

/** @brief Command kinds. */
typedef enum {
    OPENNMSMODEM_CMD_CONNECT,         ///< CONNECT mycall remote.
    OPENNMSMODEM_CMD_CONNECT_VIA,     ///< CONNECT mycall remote VIA d1 [d2].
    OPENNMSMODEM_CMD_MYCALL,          ///< MYCALL calls (invalid flag when malformed).
    OPENNMSMODEM_CMD_GATEWAY,         ///< GATEWAY ...
    OPENNMSMODEM_CMD_CQFRAME,         ///< CQFRAME call [bw].
    OPENNMSMODEM_CMD_DISCONNECT,      ///< DISCONNECT.
    OPENNMSMODEM_CMD_ABORT,           ///< ABORT.
    OPENNMSMODEM_CMD_CHAT,            ///< CHAT ON/OFF, LISTEN CQ.
    OPENNMSMODEM_CMD_WINLINK,         ///< WINLINK SESSION.
    OPENNMSMODEM_CMD_P2P,             ///< P2P SESSION.
    OPENNMSMODEM_CMD_RETRIES,         ///< RETRIES n (invalid flag outside 0..255).
    OPENNMSMODEM_CMD_LISTEN,          ///< LISTEN ON/OFF.
    OPENNMSMODEM_CMD_PUBLIC,          ///< PUBLIC ON/OFF.
    OPENNMSMODEM_CMD_CWID,            ///< CWID ON/OFF.
    OPENNMSMODEM_CMD_COMPRESSION,     ///< COMPRESSION OFF/ON/TEXT/FILES (ON selects TEXT).
    OPENNMSMODEM_CMD_IGNORE_KISS_DCD, ///< IGNOREKISSDCD ON/OFF.
    OPENNMSMODEM_CMD_BW,              ///< BW500, BW2300, BW2750.
    OPENNMSMODEM_CMD_TUNE_OFF,        ///< TUNE OFF.
    OPENNMSMODEM_CMD_TUNE_QUERY,      ///< TUNE ?.
    OPENNMSMODEM_CMD_TUNE,            ///< TUNE drive.
    OPENNMSMODEM_CMD_DRIVE_LEVEL,     ///< DRIVELEVEL drive.
    OPENNMSMODEM_CMD_CLEAN_TX_BUFFER, ///< CLEANTXBUFFER.
    OPENNMSMODEM_CMD_VERSION,         ///< VERSION.
#if OPENNMSMODEM_HAVE_GUI
    OPENNMSMODEM_CMD_GUI, ///< NMSGUI ON/OFF: opennmsmodem extension that switches the GUI lines (METER, SPECTRUM, CONST, IND) on or off; built when USE_GUI
                          ///< is 1.
#endif
} opennmsmodem_cmd_kind;

/** @brief Result of a drive level argument. */
typedef enum {
    OPENNMSMODEM_DRIVE_DB,           ///< Valid level in db.
    OPENNMSMODEM_DRIVE_OUT_OF_RANGE, ///< Numeric but outside -30..0.
    OPENNMSMODEM_DRIVE_NOT_NUMERIC,  ///< Not a number.
} opennmsmodem_drive_kind;

/** @brief Parsed command. */
typedef struct {
    opennmsmodem_cmd_kind kind;           ///< Kind.
    bool on;                              ///< ON/OFF commands.
    bool invalid;                         ///< MYCALL/RETRIES: malformed argument.
    char mycall[OPENNMSMODEM_CALL_MAX];   ///< CONNECT: own call, in canonical form (opennmsmodem_call_canonical()).
    char remote[OPENNMSMODEM_CALL_MAX];   ///< CONNECT: remote call as spelled by the host; CQFRAME: call.
    char vias[2][OPENNMSMODEM_CALL_MAX];  ///< CONNECT VIA: digipeaters, in canonical form.
    size_t nvias;                         ///< CONNECT VIA: number of digipeaters.
    char calls[5][OPENNMSMODEM_CALL_MAX]; ///< MYCALL: calls as spelled by the host.
    size_t ncalls;                        ///< MYCALL: number of calls.
    bool has_bw;                          ///< CQFRAME: bandwidth word present.
    bool extra_args;                      ///< CQFRAME: more than call and bandwidth word, or an empty last field (VARA FM ignores them).
    char bw_word[32];                     ///< CQFRAME: bandwidth word, printable (control characters become '?').
    uint8_t retries;                      ///< RETRIES: value.
    opennmsmodem_compression comp;        ///< COMPRESSION: mode.
    opennmsmodem_bw bw;                   ///< BWxxx: bandwidth.
    opennmsmodem_drive_kind drive;        ///< TUNE/DRIVELEVEL: argument kind.
    int drive_db;                         ///< TUNE/DRIVELEVEL: level.
} opennmsmodem_command;

/**
 * @brief Parses a command line (without the CR).
 * @param line Line.
 * @param out Receives the command.
 * @return False for an unknown or malformed command (answered with WRONG).
 */
bool opennmsmodem_cmd_parse(const char *line, opennmsmodem_command *out);

/**
 * @brief Describes a parsed command as a structured, human-readable line for the console echo.
 *
 * The text names the command kind in CamelCase and lists its arguments between braces or parentheses. Examples:
 * "Connect { mycall: \"TEST0\", remote: \"N1CALL\" }", "Retries(Ok(3))", "Tune(Db(-6))", "Disconnect".
 *
 * @param c Command.
 * @param b Receives the text (always terminated).
 * @param cap Size of b.
 */
void opennmsmodem_cmd_describe(const opennmsmodem_command *c, char *b, size_t cap);

/**
 * @brief Validates a call (base 1..7 letters/digits, suffix T/R/X/L, 1..9 or 01..19) and gives it in upper case.
 *
 * The spelling of the suffix is kept: "-01" stays "-01" and "-16" stays "-16", as VARA keeps them. VARA hashes its own
 * calls with the spelling the host gave, so the calls of the MYCALL list and the target of a CONNECT keep it here too;
 * the parser writes the own call of a CONNECT and the digipeaters of a route in the form opennmsmodem_call_canonical() defines,
 * the form a peer unpacks from the air. Every call the host gives (MYCALL, CONNECT, VIA, CQFRAME, --call) goes through
 * this function.
 *
 * @param t Call.
 * @param out Receives the validated call in upper case (OPENNMSMODEM_CALL_MAX bytes).
 * @return False when invalid.
 */
bool opennmsmodem_valid_call(const char *t, char *out);

/**
 * @brief Call as shown in responses: a "-R/-T/-X/-L" suffix of a 7-character base loses its dash, and unprintable
 *        characters and spaces become '?'.
 * @param c Call.
 * @param out Receives the text.
 * @param cap Capacity of out.
 */
void opennmsmodem_shown_call(const char *c, char *out, size_t cap);

/**
 * @brief Copies a text keeping printable ASCII characters (space included) and replacing every control character
 *        and every whole non-ASCII UTF-8 sequence with one '?'.
 * @param s Text.
 * @param out Receives the text.
 * @param cap Capacity of out.
 */
void opennmsmodem_printable(const char *s, char *out, size_t cap);

/**
 * @brief Formats a double as the shortest decimal text that converts back to exactly the same value, never in
 *        exponent notation ("NaN" for a NaN, "inf" and "-inf" for the infinities).
 * @param v Value.
 * @param out Receives the text.
 * @param cap Capacity of out.
 */
void opennmsmodem_fmt_f64(double v, char *out, size_t cap);

/** @brief Kind of an input from the host ports. */
typedef enum {
    OPENNMSMODEM_IN_COMMAND,   ///< Parsed command.
    OPENNMSMODEM_IN_WRONG,     ///< Unparsed command line.
    OPENNMSMODEM_IN_DATA,      ///< Data from the data port.
    OPENNMSMODEM_IN_CONNECTED, ///< A command client attached (a data client is not announced).
    OPENNMSMODEM_IN_CLOSED,    ///< A client detached (both ports are closed).
} opennmsmodem_input_kind;

/** @brief Input from the host ports. */
typedef struct {
    opennmsmodem_input_kind kind; ///< Kind.
    opennmsmodem_command cmd;     ///< OPENNMSMODEM_IN_COMMAND.
    opennmsmodem_bytes data;      ///< OPENNMSMODEM_IN_WRONG: line; OPENNMSMODEM_IN_DATA: bytes (owned).
} opennmsmodem_host_input;

/** @brief Opaque host server. */
typedef struct opennmsmodem_host opennmsmodem_host;

/**
 * @brief Binds the command port and the data port (port + 1) and starts serving.
 * @param addr Address to bind (a numeric address or a host name). NULL or an empty string is refused with EINVAL.
 * @param port Command port (0 picks free ports).
 * @return Server, NULL on error (errno set: EINVAL for a bad address, EADDRINUSE when the port is taken, EACCES when the
 *         bind is refused, EIO otherwise).
 */
opennmsmodem_host *opennmsmodem_host_bind(const char *addr, uint16_t port);

/**
 * @brief Stops the server.
 * @param h Server (may be NULL).
 */
void opennmsmodem_host_free(opennmsmodem_host *h);

/**
 * @brief Takes the next input without blocking.
 * @param h Server.
 * @param out Receives the input (owned by the caller).
 * @return False when the queue is empty.
 */
bool opennmsmodem_host_try_recv(opennmsmodem_host *h, opennmsmodem_host_input *out);

/**
 * @brief Stops or resumes reading the data port (back-pressure).
 * @param h Server.
 * @param on True to stop reading.
 */
void opennmsmodem_host_hold_data(opennmsmodem_host *h, bool on);

/**
 * @brief Sends a response line (a CR is appended).
 * @param h Server.
 * @param s Line.
 */
void opennmsmodem_host_line(opennmsmodem_host *h, const char *s);

/**
 * @brief Sends data to the data client.
 * @param h Server.
 * @param b Bytes.
 * @param n Length.
 */
void opennmsmodem_host_data(opennmsmodem_host *h, const uint8_t *b, size_t n);

/**
 * @brief Whether a command client is attached.
 * @param h Host server.
 * @return True while a client is connected to the command port.
 */
bool opennmsmodem_host_has_cmd_client(opennmsmodem_host *h);
/**
 * @brief Whether a data client is attached.
 * @param h Host server.
 * @return True while a client is connected to the data port.
 */
bool opennmsmodem_host_has_data_client(opennmsmodem_host *h);
/**
 * @brief Whether the command port listens on a loopback address only.
 *
 * Clients on other hosts are never checked against the allowed account, so a port bound elsewhere is open to every
 * host that can reach it.
 *
 * @param h Host server.
 * @return True for 127.0.0.0/8 or ::1, false for any other address (including the wildcard address).
 */
bool opennmsmodem_host_is_loopback(const opennmsmodem_host *h);
/**
 * @brief Bound command port.
 * @param h Host server.
 * @return TCP port the command socket is bound to.
 */
uint16_t opennmsmodem_host_cmd_port(const opennmsmodem_host *h);
/**
 * @brief Bound data port.
 * @param h Host server.
 * @return TCP port the data socket is bound to.
 */
uint16_t opennmsmodem_host_data_port(const opennmsmodem_host *h);

/**
 * @brief Releases the payload of an input.
 * @param in Input.
 */
void opennmsmodem_host_input_free(opennmsmodem_host_input *in);

/**
 * @brief Escapes a KISS frame.
 * @param cmd Command byte.
 * @param data Payload.
 * @param n Length.
 * @param out Receives the frame (appended).
 */
void opennmsmodem_kiss_escape(uint8_t cmd, const uint8_t *data, size_t n, opennmsmodem_bytes *out);

/** @brief KISS stream deframer. */
typedef struct {
    opennmsmodem_bytes acc; ///< Bytes of the frame in progress.
    bool long_;             ///< The frame exceeded the limit.
} opennmsmodem_kiss_deframer;

/** @brief One KISS frame. */
typedef struct {
    uint8_t cmd;             ///< Command: the low nibble of the KISS command byte.
    uint8_t port;            ///< KISS port: the high nibble of the KISS command byte.
    opennmsmodem_bytes data; ///< Unescaped payload (owned).
} opennmsmodem_kiss_frame_in;

/** @brief List of KISS frames. */
typedef OPENNMSMODEM_VEC(opennmsmodem_kiss_frame_in) opennmsmodem_kiss_frames;

/**
 * @brief Feeds stream bytes and returns the accepted frames.
 *
 * A frame is accepted when its command (low nibble of the command byte) is 0, 1 or 2 and its length is valid for that
 * command. Frames of every KISS port are accepted; the port is reported in opennmsmodem_kiss_frame_in::port.
 *
 * @param d Deframer.
 * @param bytes Bytes.
 * @param n Length.
 * @param out Receives the frames (appended).
 */
void opennmsmodem_kiss_deframer_feed(opennmsmodem_kiss_deframer *d, const uint8_t *bytes, size_t n, opennmsmodem_kiss_frames *out);

/** @brief Opaque KISS server. */
typedef struct opennmsmodem_kiss_server opennmsmodem_kiss_server;

/**
 * @brief Binds the KISS port (NULL on error).
 * @param addr Address to listen on (a numeric address or a host name). NULL or an empty string is refused with EINVAL.
 * @param port TCP port to listen on (0 picks a free port).
 * @return New server, or NULL when the port cannot be bound (errno set as for opennmsmodem_host_bind()).
 */
opennmsmodem_kiss_server *opennmsmodem_kiss_server_bind(const char *addr, uint16_t port);
/**
 * @brief Stops the KISS server.
 * @param k Server to stop; its listening socket and client connections are closed.
 */
void opennmsmodem_kiss_server_free(opennmsmodem_kiss_server *k);
/**
 * @brief Whether any client is attached.
 * @param k Server.
 * @return True when at least one KISS client is connected.
 */
bool opennmsmodem_kiss_server_has_clients(opennmsmodem_kiss_server *k);
/**
 * @brief Sends a frame to every client.
 * @param k Server.
 * @param cmd KISS command byte.
 * @param data Frame payload, escaped before sending.
 * @param n Payload length in bytes.
 */
void opennmsmodem_kiss_server_send(opennmsmodem_kiss_server *k, uint8_t cmd, const uint8_t *data, size_t n);
/**
 * @brief Takes the next received frame without blocking (false when none).
 * @param k Server.
 * @param out Receives the frame; its payload is owned by the caller.
 * @return True when a frame was taken, false when none is waiting.
 */
bool opennmsmodem_kiss_server_try_recv(opennmsmodem_kiss_server *k, opennmsmodem_kiss_frame_in *out);
/**
 * @brief Bound port.
 * @param k Server.
 * @return TCP port the server is bound to.
 */
uint16_t opennmsmodem_kiss_server_port(const opennmsmodem_kiss_server *k);

/**
 * @brief Sets the function receiving the server's log lines (default: stderr).
 * @param f Function.
 */
void opennmsmodem_host_set_log(void (*f)(const char *line));

/**
 * @brief Sets which local account may use the command, data and KISS ports.
 *
 * Applies to the servers bound before and after the call. The value is handed to the network port with every client it
 * accepts (opennmsmodem_port_net_accept()): a client on the same host is identified by the port and served when its
 * owner is the privileged account, the account of this process, or @p uid; a local client whose owner cannot be found is
 * refused. Clients on other hosts are always served: the listen address decides whether they can reach the ports. The
 * default is -1.
 *
 * @param uid Allowed account, or a negative value to serve every client without a check.
 */
void opennmsmodem_host_set_allowed_uid(long uid);

#endif // LIBMODEMNETWORK_HOST_H
