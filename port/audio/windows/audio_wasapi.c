/// @file audio_wasapi.c
/// @brief WASAPI capture and playback in shared mode, event driven (Windows Vista and later).
///
/// Every stream is opened on the endpoint the user named, in the format of the program (48 kHz, mono, 32-bit float). The
/// audio engine converts to and from the format of the device (AUTOCONVERTPCM with its default sample-rate converter), so
/// the driver never meets another format. Playback never goes to the default endpoint: the default-device names and an empty
/// name are refused, a name must match exactly one active endpoint (its identifier, or its unique friendly name), and
/// playback needs --radio. Capture may use the default endpoint when no name is given or the name is "default".
///
/// A dropped capture packet (AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) is reported as an overrun and the stream goes on. A
/// failure of the endpoint (it was unplugged, disabled or its format changed: AUDCLNT_E_DEVICE_INVALIDATED and the other
/// errors) fails the next read or write, so the transmit audio never moves to another device.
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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define COBJMACROS
#include <windows.h>

#include <initguid.h> // Before the headers that declare interface identifiers: they are defined in this file.

#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <propidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "audio_windows.h"
#include "opennmsmodem_port_system.h"

#define REFTIMES_PER_MS 10000LL // REFERENCE_TIME counts 100 ns.
#define RING_SAMPLES (OPENNMSMODEM_AUDIO_RATE / 2)
#define CAPTURE_BUFFER_MS 100
#define FIRST_READ_TIMEOUT_MS 5000 // The first read may wait for the device to start.
#define WAIT_SLICE_MS 50           // Longest single wait on the stream event, so a timeout is noticed without stream activity.
#define NAME_CAP 512
#define MEAN_BLOCKS 100.0 // Averaging length of the playback delay reported as latency.

typedef struct {
    IAudioClient *client;
    HANDLE event;
    UINT32 buffer_frames; // Size of the device buffer, frames.
    long stream_latency;  // Fixed latency of the stream reported by the engine, samples at OPENNMSMODEM_AUDIO_RATE (-1 when unknown).
    bool capture;
    char name[NAME_CAP]; // The name the user gave, for messages.
} wstream;

typedef struct {
    opennmsmodem_source base;
    wstream w;
    IAudioCaptureClient *cap;
    double *ring; // Samples received and not read yet.
    size_t head, count;
    bool started;       // A block has been read: later reads wait OPENNMSMODEM_AUDIO_TIMEOUT_MS at most.
    uint64_t discont;   // Dropped capture packets reported by the engine.
    uint64_t overflows; // Blocks of samples dropped because the program did not read them.
} wasapi_source;

typedef struct {
    opennmsmodem_sink base;
    wstream w;
    IAudioRenderClient *render;
    UINT32 target; // Frames kept queued ahead of the device.
    double mean;   // Average number of frames queued, -1 before the first write.
    bool primed;
    uint64_t underruns;
} wasapi_sink;

static LONG com_users;

// Makes COM available to the calling thread. The program calls the driver from one thread, so each open takes a reference
// and each free gives it back. A thread that already runs COM in another mode keeps it, which is enough for these calls.
static void com_acquire(void) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr))
        InterlockedIncrement(&com_users);
}

static void com_release(void) {
    if (com_users > 0) {
        InterlockedDecrement(&com_users);
        CoUninitialize();
    }
}

static const char *hr_name(HRESULT hr) {
    switch (hr) {
        case AUDCLNT_E_DEVICE_INVALIDATED:
            return "the audio device was removed or reconfigured (AUDCLNT_E_DEVICE_INVALIDATED)";
        case AUDCLNT_E_DEVICE_IN_USE:
            return "the audio device is in use by another program in exclusive mode (AUDCLNT_E_DEVICE_IN_USE)";
        case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
            return "the audio device does not allow this use (AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED)";
        case AUDCLNT_E_UNSUPPORTED_FORMAT:
            return "the audio format is not supported (AUDCLNT_E_UNSUPPORTED_FORMAT)";
        case AUDCLNT_E_RESOURCES_INVALIDATED:
            return "the audio resources were invalidated (AUDCLNT_E_RESOURCES_INVALIDATED)";
        case AUDCLNT_E_SERVICE_NOT_RUNNING:
            return "the Windows audio service is not running (AUDCLNT_E_SERVICE_NOT_RUNNING)";
        case E_ACCESSDENIED:
            return "access denied (check the microphone privacy setting of Windows for capture)";
        default:
            return NULL;
    }
}

static void hr_text(HRESULT hr, char *out, size_t cap) {
    const char *known = hr_name(hr);
    if (known) {
        snprintf(out, cap, "%s", known);
        return;
    }
    wchar_t w[256];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD) hr, 0, w, (DWORD) (sizeof w / sizeof *w), NULL);
    while (n > 0 && (w[n - 1] == L'\r' || w[n - 1] == L'\n' || w[n - 1] == L' '))
        n--;
    w[n] = 0;
    if (n == 0 || WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int) cap, NULL, NULL) <= 0)
        snprintf(out, cap, "error 0x%08lx", (unsigned long) hr);
}

static void fail(char *err, const char *what, const char *name, HRESULT hr) {
    char t[256];
    hr_text(hr, t, sizeof t);
    snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI %s \"%s\": %s", what, name, t);
}

static bool to_utf8(const wchar_t *w, char *out, size_t cap) {
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int) cap, NULL, NULL) > 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Endpoints

typedef struct {
    wchar_t *id;
    wchar_t *friendly;
} endpoint;

typedef struct {
    endpoint *v;
    UINT n;
} endpoint_list;

static void endpoints_free(endpoint_list *l) {
    for (UINT i = 0; i < l->n; i++) {
        CoTaskMemFree(l->v[i].id);
        free(l->v[i].friendly);
    }
    free(l->v);
    memset(l, 0, sizeof *l);
}

static IMMDeviceEnumerator *enumerator(char *err) {
    IMMDeviceEnumerator *e = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **) &e);
    if (FAILED(hr)) {
        char t[256];
        hr_text(hr, t, sizeof t);
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI: cannot create the device enumerator: %s", t);
        return NULL;
    }
    return e;
}

static wchar_t *friendly_name(IMMDevice *dev) {
    IPropertyStore *ps = NULL;
    wchar_t *copy = NULL;
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &ps))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(IPropertyStore_GetValue(ps, &PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
            copy = _wcsdup(v.pwszVal);
        PropVariantClear(&v);
        IPropertyStore_Release(ps);
    }
    return copy ? copy : _wcsdup(L"(unnamed)");
}

// Collects the active endpoints of one direction.
static bool endpoints_get(IMMDeviceEnumerator *en, bool capture, endpoint_list *out, char *err) {
    memset(out, 0, sizeof *out);
    IMMDeviceCollection *col = NULL;
    HRESULT hr = IMMDeviceEnumerator_EnumAudioEndpoints(en, capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr)) {
        fail(err, "listing", capture ? "capture" : "playback", hr);
        return false;
    }
    UINT n = 0;
    IMMDeviceCollection_GetCount(col, &n);
    out->v = calloc(n ? n : 1, sizeof *out->v);
    if (!out->v)
        abort();
    for (UINT i = 0; i < n; i++) {
        IMMDevice *dev = NULL;
        if (FAILED(IMMDeviceCollection_Item(col, i, &dev)))
            continue;
        wchar_t *id = NULL;
        if (SUCCEEDED(IMMDevice_GetId(dev, &id)) && id) {
            out->v[out->n].id = id;
            out->v[out->n].friendly = friendly_name(dev);
            out->n++;
        }
        IMMDevice_Release(dev);
    }
    IMMDeviceCollection_Release(col);
    return true;
}

static bool friendly_is_unique(const endpoint_list *l, UINT i) {
    for (UINT k = 0; k < l->n; k++)
        if (k != i && _wcsicmp(l->v[k].friendly, l->v[i].friendly) == 0)
            return false;
    return true;
}

static bool wasapi_list(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, char *err) {
    com_acquire();
    IMMDeviceEnumerator *en = enumerator(err);
    if (!en) {
        com_release();
        return false;
    }
    endpoint_list l;
    bool ok = endpoints_get(en, capture, &l, err);
    if (ok)
        for (UINT i = 0; i < l.n; i++) {
            // The friendly name is what a person recognises; two endpoints with the same name are told apart by the identifier.
            char name[NAME_CAP], desc[NAME_CAP];
            bool unique = friendly_is_unique(&l, i);
            if (to_utf8(unique ? l.v[i].friendly : l.v[i].id, name, sizeof name) && to_utf8(l.v[i].friendly, desc, sizeof desc))
                emit(ctx, name, unique ? NULL : desc);
        }
    endpoints_free(&l);
    IMMDeviceEnumerator_Release(en);
    com_release();
    return ok;
}

static bool is_default_name(const char *name) {
    return !name || !*name || name[0] == '@' || _stricmp(name, "default") == 0;
}

// Finds the endpoint a name refers to: its identifier, or its friendly name when exactly one active endpoint has it.
static bool find_endpoint(IMMDeviceEnumerator *en, bool capture, const char *name, IMMDevice **dev, char *err) {
    *dev = NULL;
    wchar_t wname[NAME_CAP];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wname, NAME_CAP) <= 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI %s \"%s\": the name is not valid UTF-8 or is too long", capture ? "capture" : "playback", name);
        return false;
    }
    endpoint_list l;
    if (!endpoints_get(en, capture, &l, err))
        return false;
    UINT hits = 0, at = 0;
    for (UINT i = 0; i < l.n; i++)
        if (wcscmp(l.v[i].id, wname) == 0 || _wcsicmp(l.v[i].friendly, wname) == 0) {
            hits++;
            at = i;
        }
    bool ok = false;
    if (hits == 1) {
        HRESULT hr = IMMDeviceEnumerator_GetDevice(en, l.v[at].id, dev);
        if (FAILED(hr))
            fail(err, capture ? "capture" : "playback", name, hr);
        else
            ok = true;
    } else if (hits == 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI %s \"%s\": no active endpoint has that name or identifier (--audio wasapi --list-devices)",
                 capture ? "capture" : "playback", name);
    } else {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI %s \"%s\": %u endpoints have that name; give the identifier (--audio wasapi --list-devices)",
                 capture ? "capture" : "playback", name, hits);
    }
    endpoints_free(&l);
    return ok;
}

// ---------------------------------------------------------------------------------------------------------------------
// Streams

static void wstream_close(wstream *w) {
    if (w->client) {
        IAudioClient_Stop(w->client);
        IAudioClient_Release(w->client);
        w->client = NULL;
    }
    if (w->event) {
        CloseHandle(w->event);
        w->event = NULL;
    }
}

// Opens a shared, event-driven stream in the program format on an endpoint and fetches the service interface.
static bool wstream_open(wstream *w, IMMDevice *dev, bool capture, const char *name, REFERENCE_TIME buffer, void **service, char *err) {
    memset(w, 0, sizeof *w);
    w->capture = capture;
    w->stream_latency = -1;
    snprintf(w->name, sizeof w->name, "%s", name);
    const char *what = capture ? "capture" : "playback";
    HRESULT hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **) &w->client);
    if (FAILED(hr)) {
        fail(err, what, name, hr);
        return false;
    }
    WAVEFORMATEX fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = OPENNMSMODEM_AUDIO_RATE;
    fmt.wBitsPerSample = 32;
    fmt.nBlockAlign = (WORD) (fmt.nChannels * fmt.wBitsPerSample / 8);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
    // The period is 0 in event-driven shared mode: the engine picks it.
    hr = IAudioClient_Initialize(w->client, AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, buffer, 0,
                                 &fmt, NULL);
    if (FAILED(hr)) {
        fail(err, what, name, hr);
        wstream_close(w);
        return false;
    }
    w->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!w->event || FAILED(hr = IAudioClient_SetEventHandle(w->client, w->event)) || FAILED(hr = IAudioClient_GetBufferSize(w->client, &w->buffer_frames)) ||
        FAILED(hr = IAudioClient_GetService(w->client, capture ? &IID_IAudioCaptureClient : &IID_IAudioRenderClient, service))) {
        fail(err, what, name, w->event ? hr : E_FAIL);
        wstream_close(w);
        return false;
    }
    REFERENCE_TIME lat = 0;
    if (SUCCEEDED(IAudioClient_GetStreamLatency(w->client, &lat)))
        w->stream_latency = (long) (lat * OPENNMSMODEM_AUDIO_RATE / 10000000LL);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Capture

// Moves what the engine has captured into the ring of samples. Returns the failing result, or S_OK.
static HRESULT source_pump(wasapi_source *s) {
    for (;;) {
        UINT32 packet = 0;
        HRESULT hr = IAudioCaptureClient_GetNextPacketSize(s->cap, &packet);
        if (FAILED(hr))
            return hr;
        if (packet == 0)
            return S_OK;
        BYTE *data = NULL;
        UINT32 frames = 0;
        DWORD flags = 0;
        hr = IAudioCaptureClient_GetBuffer(s->cap, &data, &frames, &flags, NULL, NULL);
        if (FAILED(hr))
            return hr;
        if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) {
            uint64_t d = ++s->discont;
            if ((d & (d - 1)) == 0)
                opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "WASAPI capture \"%s\": audio was lost between the device and the program (%llu times)",
                                            s->w.name, (unsigned long long) d);
        }
        const float *f = (const float *) data;
        for (UINT32 i = 0; i < frames; i++) {
            if (s->count == RING_SAMPLES) { // The program is behind: the oldest sample goes.
                s->head = (s->head + 1) % RING_SAMPLES;
                s->count--;
                s->overflows++;
            }
            s->ring[(s->head + s->count) % RING_SAMPLES] = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0 : (double) f[i];
            s->count++;
        }
        IAudioCaptureClient_ReleaseBuffer(s->cap, frames);
    }
}

static bool source_read(opennmsmodem_source *base, double *x, size_t n, char *err) {
    wasapi_source *s = (wasapi_source *) base;
    uint64_t t0 = opennmsmodem_port_audio_clock_ns();
    uint64_t limit = (uint64_t) (s->started ? OPENNMSMODEM_AUDIO_TIMEOUT_MS : FIRST_READ_TIMEOUT_MS) * 1000000ULL;
    for (;;) {
        HRESULT hr = source_pump(s);
        if (FAILED(hr)) {
            fail(err, "capture", s->w.name, hr);
            return false;
        }
        if (s->count >= n)
            break;
        uint64_t waited = opennmsmodem_port_audio_clock_ns() - t0;
        if (waited >= limit) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI capture \"%s\": no audio for %llu ms", s->w.name, (unsigned long long) (limit / 1000000ULL));
            return false;
        }
        WaitForSingleObject(s->w.event, WAIT_SLICE_MS);
    }
    for (size_t i = 0; i < n; i++)
        x[i] = s->ring[(s->head + i) % RING_SAMPLES];
    s->head = (s->head + n) % RING_SAMPLES;
    s->count -= n;
    s->started = true;
    return true;
}

static long source_backlog(opennmsmodem_source *base) {
    wasapi_source *s = (wasapi_source *) base;
    UINT32 packet = 0;
    // Samples still inside the engine count too: they are ready to be read after the next pump.
    if (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(s->cap, &packet)))
        return (long) (s->count + packet);
    return (long) s->count;
}

static long source_lag(opennmsmodem_source *base) {
    return ((wasapi_source *) base)->w.stream_latency;
}

static void source_free(opennmsmodem_source *base) {
    wasapi_source *s = (wasapi_source *) base;
    if (s->discont || s->overflows)
        opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_INFO, "WASAPI capture \"%s\": %llu discontinuities, %llu blocks dropped", s->w.name,
                                    (unsigned long long) s->discont, (unsigned long long) s->overflows);
    if (s->cap)
        IAudioCaptureClient_Release(s->cap);
    wstream_close(&s->w);
    free(s->ring);
    free(s);
    com_release();
}

static const opennmsmodem_source_ops source_ops = {source_read, source_backlog, source_lag, source_free};

// ---------------------------------------------------------------------------------------------------------------------
// Playback

// Appends frames of silence, up to the room in the device buffer.
static HRESULT sink_silence(wasapi_sink *k, UINT32 frames) {
    BYTE *p = NULL;
    HRESULT hr = IAudioRenderClient_GetBuffer(k->render, frames, &p);
    if (FAILED(hr))
        return hr;
    return IAudioRenderClient_ReleaseBuffer(k->render, frames, AUDCLNT_BUFFERFLAGS_SILENT);
}

static bool sink_write(opennmsmodem_sink *base, const double *x, size_t n, bool keyed, char *err) {
    wasapi_sink *k = (wasapi_sink *) base;
    UINT32 pad = 0;
    HRESULT hr = IAudioClient_GetCurrentPadding(k->w.client, &pad);
    if (FAILED(hr)) {
        fail(err, "playback", k->w.name, hr);
        return false;
    }
    if (!k->primed) {
        // The queue starts at its target length, so the first blocks find the device fed.
        UINT32 room = k->w.buffer_frames > pad ? k->w.buffer_frames - pad : 0;
        UINT32 prime = k->target < room ? k->target : room;
        if (prime && FAILED(hr = sink_silence(k, prime))) {
            fail(err, "playback", k->w.name, hr);
            return false;
        }
        hr = IAudioClient_Start(k->w.client);
        if (FAILED(hr)) {
            fail(err, "playback", k->w.name, hr);
            return false;
        }
        k->primed = true;
        pad += prime;
    }
    // Silence is not queued beyond the target length, so the delay of a later burst stays short; the two clocks (capture and
    // playback) are not the same and the queue is what absorbs the difference.
    if (!keyed && pad >= k->target)
        goto account;
    uint64_t t0 = opennmsmodem_port_audio_clock_ns();
    for (;;) {
        UINT32 room = k->w.buffer_frames > pad ? k->w.buffer_frames - pad : 0;
        if (room >= n)
            break;
        if (opennmsmodem_port_audio_clock_ns() - t0 >= (uint64_t) OPENNMSMODEM_AUDIO_TIMEOUT_MS * 1000000ULL) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI playback \"%s\": the device did not take audio for %d ms", k->w.name, OPENNMSMODEM_AUDIO_TIMEOUT_MS);
            return false;
        }
        WaitForSingleObject(k->w.event, WAIT_SLICE_MS);
        if (FAILED(hr = IAudioClient_GetCurrentPadding(k->w.client, &pad))) {
            fail(err, "playback", k->w.name, hr);
            return false;
        }
    }
    {
        BYTE *p = NULL;
        hr = IAudioRenderClient_GetBuffer(k->render, (UINT32) n, &p);
        if (FAILED(hr)) {
            fail(err, "playback", k->w.name, hr);
            return false;
        }
        float *f = (float *) p;
        for (size_t i = 0; i < n; i++)
            f[i] = (float) opennmsmodem_audio_clamp(x[i], -1.0, 1.0);
        IAudioRenderClient_ReleaseBuffer(k->render, (UINT32) n, 0);
        if (pad == 0 && keyed) { // The device had nothing left to play while a burst was being sent.
            uint64_t u = ++k->underruns;
            if ((u & (u - 1)) == 0)
                opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "WASAPI playback \"%s\": the device ran out of audio (%llu times)", k->w.name,
                                            (unsigned long long) u);
        }
        pad += (UINT32) n;
    }
account:
    k->mean = k->mean < 0 ? (double) pad : k->mean + ((double) pad - k->mean) / MEAN_BLOCKS;
    return true;
}

static long sink_latency(opennmsmodem_sink *base) {
    wasapi_sink *k = (wasapi_sink *) base;
    double queued = k->mean < 0 ? (double) k->target : k->mean;
    return (long) queued + (k->w.stream_latency > 0 ? k->w.stream_latency : 0);
}

static void sink_free(opennmsmodem_sink *base) {
    wasapi_sink *k = (wasapi_sink *) base;
    if (k->render)
        IAudioRenderClient_Release(k->render);
    // Stopping the client lets nothing more reach the endpoint: the transmit audio ends with the sink.
    wstream_close(&k->w);
    free(k);
    com_release();
}

static const opennmsmodem_sink_ops sink_ops = {sink_write, sink_latency, sink_free, NULL, NULL};

// ---------------------------------------------------------------------------------------------------------------------
// Opening

static bool default_endpoint(IMMDeviceEnumerator *en, IMMDevice **dev, char *err) {
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eCapture, eConsole, dev);
    if (FAILED(hr)) {
        fail(err, "capture", "default", hr);
        return false;
    }
    return true;
}

static bool wasapi_open(const opennmsmodem_audio_params *params, opennmsmodem_source **src, opennmsmodem_sink **sink, char *err) {
    *src = NULL;
    *sink = NULL;
    err[0] = 0;
    const char *capture = params->capture, *playback = params->playback;
    if (playback) {
        if (!params->radio) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR,
                     "refusing WASAPI playback to \"%s\": without --radio only the null driver may play (a real radio interface needs --radio)", playback);
            return false;
        }
        if (is_default_name(playback)) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR,
                     "refusing WASAPI playback to \"%s\": it routes to whatever the default device is; name the endpoint (--audio wasapi --list-devices)",
                     playback && *playback ? playback : "(no device named)");
            return false;
        }
    }
    com_acquire();
    IMMDeviceEnumerator *en = enumerator(err);
    if (!en) {
        com_release();
        return false;
    }
    IMMDevice *cdev = NULL, *pdev = NULL;
    bool ok = is_default_name(capture) ? default_endpoint(en, &cdev, err) : find_endpoint(en, true, capture, &cdev, err);
    if (ok && playback)
        ok = find_endpoint(en, false, playback, &pdev, err);
    IMMDeviceEnumerator_Release(en);
    wasapi_sink *k = NULL;
    wasapi_source *s = NULL;
    if (ok && playback) {
        k = calloc(1, sizeof *k);
        if (!k)
            abort();
        k->base.ops = &sink_ops;
        k->target = (UINT32) ((uint64_t) params->tx_buffer_ms * OPENNMSMODEM_AUDIO_RATE / 1000);
        k->mean = -1.0;
        // The device buffer holds the target and room for a few blocks more.
        REFERENCE_TIME buf = ((REFERENCE_TIME) params->tx_buffer_ms * 2 + 20) * REFTIMES_PER_MS;
        ok = wstream_open(&k->w, pdev, false, playback, buf, (void **) &k->render, err);
        if (!ok) {
            free(k);
            k = NULL;
        }
    }
    if (ok) {
        s = calloc(1, sizeof *s);
        if (!s)
            abort();
        s->base.ops = &source_ops;
        s->ring = calloc(RING_SAMPLES, sizeof *s->ring);
        if (!s->ring)
            abort();
        ok = wstream_open(&s->w, cdev, true, is_default_name(capture) ? "default" : capture, (REFERENCE_TIME) CAPTURE_BUFFER_MS * REFTIMES_PER_MS,
                          (void **) &s->cap, err);
        if (ok)
            ok = SUCCEEDED(IAudioClient_Start(s->w.client));
        if (!ok && err[0] == 0)
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "WASAPI capture \"%s\": the stream did not start", s->w.name);
        if (!ok) {
            free(s->ring);
            free(s);
            s = NULL;
        }
    }
    if (cdev)
        IMMDevice_Release(cdev);
    if (pdev)
        IMMDevice_Release(pdev);
    if (!ok) {
        if (k) {
            if (k->render)
                IAudioRenderClient_Release(k->render);
            wstream_close(&k->w);
            free(k);
        }
        com_release();
        return false;
    }
    // One COM reference per object: the one taken above belongs to the source, the sink takes its own.
    if (k)
        com_acquire();
    *src = &s->base;
    *sink = k ? &k->base : NULL;
    return true;
}

const opennmsmodem_audio_driver opennmsmodem_windows_driver_wasapi = {
    .name = "wasapi",
    .summary = "Windows Audio Session API, shared mode (the endpoints of the Windows sound settings)",
    .list = wasapi_list,
    .open = wasapi_open,
};
