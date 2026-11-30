/**
 * @file arq_link.h
 * @brief Link state shared by the HF and FM sessions: timers, compression, receive reordering and queue hints.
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

#ifndef LIBMODEMCOMMON_ARQ_LINK_H
#define LIBMODEMCOMMON_ARQ_LINK_H

#include "arq_core.h"

/** @brief Receive reordering: bytes of a lost first frame are filled in when its retransmission arrives. */
typedef struct {
    OPENNMSMODEM_VEC(int16_t) s; ///< Slots, -1 when still empty.
} opennmsmodem_reorder;

/** @brief Most slots (bytes) the receive reordering buffer holds, far above the payload of one frame. */
#define OPENNMSMODEM_REORDER_MAX 65536

/**
 * @brief Places received bytes in the first free slots after skipping some, and returns the completed prefix.
 *
 * A gap that is not filled in time keeps its slots. When placing the bytes would need more than OPENNMSMODEM_REORDER_MAX slots,
 * nothing is placed and the buffer is left unchanged, so the caller can refuse the frame and have it sent again.
 *
 * @param r Reorder buffer.
 * @param data Bytes.
 * @param n Number of bytes.
 * @param skip Free slots to leave before the first byte.
 * @param out Receives the contiguous bytes now complete (appended).
 * @return False when the bytes were refused because they would exceed OPENNMSMODEM_REORDER_MAX, true otherwise.
 */
bool opennmsmodem_reorder_put(opennmsmodem_reorder *r, const uint8_t *data, size_t n, size_t skip, opennmsmodem_bytes *out);

/** @brief Link state of a session. */
typedef struct {
    opennmsmodem_reorder slots;       ///< Receive reordering.
    bool has_turn_compressed;         ///< turn_compressed is set.
    bool turn_compressed;             ///< The peer's turn is text-compressed.
    opennmsmodem_compression comp;    ///< Compression of the link.
    opennmsmodem_files_stager files;  ///< Files-mode stager.
    opennmsmodem_b2f b2f;             ///< B2F snooper.
    opennmsmodem_time deadline;       ///< Protocol deadline.
    opennmsmodem_time watchdog;       ///< Link watchdog.
    opennmsmodem_time idle_timer;     ///< Idle poll timer.
    uint32_t idle_ticks;              ///< Idle polls sent.
    bool disc_now;                    ///< Disconnect as soon as possible.
    bool disc_after_tx;               ///< Disconnect once the queue is sent.
    uint32_t disc_timeouts;           ///< Timeouts while disconnecting.
    opennmsmodem_files_reader reader; ///< Files-mode reassembly.
} opennmsmodem_link;

/**
 * @brief Initialises a link.
 * @param l Link.
 */
void opennmsmodem_link_init(opennmsmodem_link *l);

/**
 * @brief Releases a link.
 * @param l Link.
 */
void opennmsmodem_link_free(opennmsmodem_link *l);

/**
 * @brief Earliest pending timer.
 * @param l Link.
 * @return Time, OPENNMSMODEM_NO_TIME when none.
 */
opennmsmodem_time opennmsmodem_link_next_deadline(const opennmsmodem_link *l);

/**
 * @brief Whether the link uses text compression.
 * @param l Link.
 * @return True for text compression.
 */
static inline bool opennmsmodem_link_text(const opennmsmodem_link *l) {
    return l->comp == OPENNMSMODEM_COMP_TEXT;
}

/**
 * @brief Counts an idle tick when the idle timer fired.
 * @param l Link.
 * @param now Current time.
 * @param ticks Receives the idle ticks.
 * @return True when the timer fired.
 */
bool opennmsmodem_link_idle_fired(opennmsmodem_link *l, opennmsmodem_time now, uint32_t *ticks);

/**
 * @brief Queues host data for transmission.
 * @param l Link.
 * @param now Current time.
 * @param connected Link is up.
 * @param data Data.
 * @param n Length.
 * @param buf Transmit queue.
 */
void opennmsmodem_link_queue(opennmsmodem_link *l, opennmsmodem_time now, bool connected, const uint8_t *data, size_t n, opennmsmodem_bytes *buf);

/**
 * @brief Converts the queue to files-mode chunks when the link starts in files mode.
 * @param l Link.
 * @param buf Transmit queue.
 */
void opennmsmodem_link_start_files(const opennmsmodem_link *l, opennmsmodem_bytes *buf);

/**
 * @brief Drops the queued data that has not been put on the air (CLEANTXBUFFER).
 *
 * The first keep bytes of buf stay: they are in frames already sent and not acknowledged yet, or the peer needs them to
 * fill a gap in its receive reordering. On a connected files-mode link buf holds files-mode chunks, so the kept part is
 * extended to the end of the chunk holding byte keep - 1 (a cut chunk could not be decompressed). The files-mode stager
 * is emptied.
 *
 * @param l Link.
 * @param connected The link is up (buf then holds files-mode chunks in files mode).
 * @param buf Transmit queue.
 * @param keep Bytes at the front of buf that must stay.
 * @return Number of bytes dropped from buf and from the stager.
 */
size_t opennmsmodem_link_clear_queue(opennmsmodem_link *l, bool connected, opennmsmodem_bytes *buf, size_t keep);

/**
 * @brief Inflates a received payload when it is text-compressed.
 * @param l Link.
 * @param second Second frame of a pair (never compressed).
 * @param compressed Payload is compressed.
 * @param data Payload.
 * @param n Length.
 * @param out Receives the data (replaced).
 * @return False when decompression fails.
 */
bool opennmsmodem_link_inflate(const opennmsmodem_link *l, bool second, bool compressed, const uint8_t *data, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Applies the B2F quit seen during the turn.
 * @param l Link.
 * @param buf Transmit queue.
 */
void opennmsmodem_link_turn_quit(opennmsmodem_link *l, opennmsmodem_bytes *buf);

/**
 * @brief Whether the session should disconnect now.
 * @param l Link.
 * @param queued Bytes queued.
 * @return True to disconnect.
 */
static inline bool opennmsmodem_link_wants_qrt(const opennmsmodem_link *l, size_t queued) {
    return l->disc_now || (l->disc_after_tx && queued + l->files.stage.n == 0);
}

/** @brief Outcome of delivering received bytes. */
typedef enum {
    OPENNMSMODEM_DELIVER_OK,           ///< Delivered.
    OPENNMSMODEM_DELIVER_REORDER_FULL, ///< The reorder buffer was full: the bytes were refused and the frame must not be acknowledged.
    OPENNMSMODEM_DELIVER_FILE_CORRUPT, ///< A files-mode chunk could not be decoded: the transfer is cancelled.
} opennmsmodem_deliver;

/**
 * @brief Delivers received bytes through the reorder buffer (and files reassembly) to the host.
 * @param l Link.
 * @param data Bytes.
 * @param n Length.
 * @param skip Slots left for a lost first frame.
 * @param out Receives the host data blocks (appended).
 * @return What went wrong, OPENNMSMODEM_DELIVER_OK when nothing did.
 */
opennmsmodem_deliver opennmsmodem_link_deliver(opennmsmodem_link *l, const uint8_t *data, size_t n, size_t skip, opennmsmodem_blocks *out);

/** @brief Queue hint row: hints for one level down, the same level and the steps up. */
typedef struct {
    uint8_t down;        ///< Hint when one level down fits.
    uint8_t same;        ///< Hint when the current level fits.
    const size_t *up_d;  ///< Level steps up.
    const uint8_t *up_h; ///< Hint of each step up.
    size_t nup;          ///< Number of steps up.
} opennmsmodem_hint_row;

/**
 * @brief Whether the queue fits a number of frames at a level.
 * @param ctx Opaque context given by the caller together with the callback.
 * @param l Level (the record number for FM) at which the queue is tried.
 * @param k Number of frames of the transmission (1 or 2).
 * @return True when the queued data fits k frames sent at level l.
 */
typedef bool (*opennmsmodem_fits_fn)(void *ctx, size_t l, size_t k);

/**
 * @brief Chooses the queue hint of a frame.
 * @param l Current level.
 * @param n Top level.
 * @param rows Rows for one and two frames.
 * @param max Hint when nothing fits.
 * @param fits Fit test.
 * @param ctx Context of the fit test.
 * @return Queue hint, at most max.
 */
uint8_t opennmsmodem_queue_hint_by(size_t l, size_t n, const opennmsmodem_hint_row rows[2], uint8_t max, opennmsmodem_fits_fn fits, void *ctx);

/** @brief Kind of a session output. */
typedef enum {
    OPENNMSMODEM_OUT_TX,     ///< Transmission request.
    OPENNMSMODEM_OUT_LISTEN, ///< Receiver configuration.
    OPENNMSMODEM_OUT_HOST,   ///< Host event.
} opennmsmodem_out_kind;

#endif // LIBMODEMCOMMON_ARQ_LINK_H
