/// @file iface_audio.c
/// @brief Sound-card radio interface ("--iface audio"): receive from the capture device, transmit into the playback
///        device through a driver of the audio port (Linux: ALSA, PulseAudio / PipeWire), the radio keyed by VOX. Without
///        --radio only a null device is accepted as playback.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.
///
/// @par Origin
/// Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
/// credited here out of respect for the original author.

#include <stdio.h>
#include <string.h>

#include "iface.h"

// The interface has no options of its own: the audio devices and the PTT options are shared with the other
// interfaces.
typedef struct {
    char unused;
} audio_state;

static void audio_defaults(void *st) {
    (void) st;
}

static bool audio_take(void *st, const char *k, const char *v, char *err) {
    (void) st;
    (void) v;
    snprintf(err, OPENNMSMODEM_IFACE_ERR, "unknown option %s", k);
    return false;
}

static bool audio_check_idle(const void *st, const char *selected, char *err) {
    (void) st;
    (void) selected;
    (void) err;
    return true;
}

static bool audio_check(const void *st, const opennmsmodem_iface_env *e, char *err) {
    (void) st;
    bool null_audio = !strcmp(e->audio, "null");
    if (!e->capture[0] && !null_audio) {
        snprintf(err, OPENNMSMODEM_IFACE_ERR, "--capture is required");
        return false;
    }
    if (!e->playback[0] && !null_audio) {
        snprintf(err, OPENNMSMODEM_IFACE_ERR, "--capture and --playback are required");
        return false;
    }
    if (e->radio && !e->ptt_vox && !e->ptt_line) {
        snprintf(err, OPENNMSMODEM_IFACE_ERR,
                 "--radio with --iface audio needs --ptt vox (the radio keyed by VOX) or a PTT line driver "
                 "(--ptt rts, cm108, gpio, rigctld, ...: see --help)");
        return false;
    }
    if (e->radio && null_audio) {
        snprintf(err, OPENNMSMODEM_IFACE_ERR, "--audio null cannot transmit: use a driver of the audio port (see --list-devices) with --radio --ptt vox");
        return false;
    }
    return true;
}

static bool audio_open(const void *st, const opennmsmodem_iface_env *e, opennmsmodem_iface_link *l, char *err) {
    (void) st;
    if (!opennmsmodem_audio_open(e->audio, e->capture, e->playback, e->radio, e->tx_buffer_ms, &l->src, &l->sink, err))
        return false;
    bool null_audio = !strcmp(e->audio, "null");
    snprintf(l->rx_name, sizeof l->rx_name, "%s", null_audio || !e->capture[0] ? "null" : e->capture);
    snprintf(l->tx_name, sizeof l->tx_name, "%s", null_audio || !e->playback[0] ? "null" : e->playback);
    snprintf(l->tx_desc, sizeof l->tx_desc, "%s", l->tx_name);
    return true;
}

const opennmsmodem_iface opennmsmodem_iface_audio = {
    .name = "audio",
    .summary = "sound card radio: capture and playback through an audio port driver (or null), keyed by VOX",
    .usage = "opennmsmodem [--config FILE] [--iface audio] --call CALL --capture SOURCE --playback SINK [options]\n",
    .help = NULL,
    .options = NULL,
    .noptions = 0,
    .state_size = sizeof(audio_state),
    .defaults = audio_defaults,
    .take = audio_take,
    .check_idle = audio_check_idle,
    .check = audio_check,
    .open = audio_open,
    .action = NULL,
};
