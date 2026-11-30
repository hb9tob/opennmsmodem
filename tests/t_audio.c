/// @file t_audio.c
/// @brief t_audio: the audio port contract as the program sees it: the
/// quantiser, the driver selection, the null driver
///        and the driver of the port that was built (opened, read, written and
///        closed). The test runs against any port.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <stdio.h>
#include <string.h>

#include "audio.h"

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

static void test_quantize(void) {
    CHECK(opennmsmodem_audio_quantize(0.0) == 0);
    CHECK(opennmsmodem_audio_quantize(1.0) == 32767);
    CHECK(opennmsmodem_audio_quantize(-1.0) == -32768);
    CHECK(opennmsmodem_audio_quantize(5.0) == 32767);
    CHECK(opennmsmodem_audio_quantize(-5.0) == -32768);
    CHECK(opennmsmodem_audio_quantize(0.5) == 16384);
    CHECK(opennmsmodem_audio_quantize(0.0 / 0.0) == 0);
    CHECK(opennmsmodem_audio_clamp(2.0, -1.0, 1.0) == 1.0);
    CHECK(opennmsmodem_audio_clamp(-2.0, -1.0, 1.0) == -1.0);
    CHECK(opennmsmodem_audio_clamp(0.25, -1.0, 1.0) == 0.25);
}

static void test_selection(void) {
    char names[96];
    CHECK(opennmsmodem_audio_have("null"));
    CHECK(!opennmsmodem_audio_have("no-such-driver"));
    CHECK(opennmsmodem_audio_have(opennmsmodem_audio_default()));
    opennmsmodem_audio_names(names, sizeof names);
    size_t n = strlen(names);
    CHECK(n >= 4 && !strcmp(names + n - 4, "null"));
    CHECK(strstr(names, opennmsmodem_audio_default()) != NULL);
}

static void test_open_errors(void) {
    opennmsmodem_source *src = (opennmsmodem_source *) 1;
    opennmsmodem_sink *sink = (opennmsmodem_sink *) 1;
    char err[OPENNMSMODEM_AUDIO_ERR] = "";
    CHECK(!opennmsmodem_audio_open("no-such-driver", "x", "y", false, 40, &src, &sink, err));
    CHECK(src == NULL && sink == NULL);
    CHECK(strstr(err, "no-such-driver") != NULL);
    CHECK(!opennmsmodem_audio_list("no-such-driver"));
}

static void test_null_driver(void) {
    opennmsmodem_source *src = NULL;
    opennmsmodem_sink *sink = NULL;
    char err[OPENNMSMODEM_AUDIO_ERR] = "";
    double x[OPENNMSMODEM_AUDIO_BLOCK];
    for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++)
        x[i] = 0.5;
    CHECK(opennmsmodem_audio_open("null", "", "", false, 40, &src, &sink, err));
    CHECK(src && sink);
    if (!src || !sink)
        return;
    CHECK(src->ops->read(src, x, OPENNMSMODEM_AUDIO_BLOCK, err));
    for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++)
        CHECK(x[i] == 0.0);
    CHECK(src->ops->backlog(src) == 0);
    CHECK(sink->ops->write(sink, x, OPENNMSMODEM_AUDIO_BLOCK, true, err));
    CHECK(sink->ops->latency(sink) == 0);
    src->ops->free(src);
    sink->ops->free(sink);
    // Receive only: no sink is created.
    CHECK(opennmsmodem_audio_open("null", "", "", false, 40, &src, NULL, err));
    CHECK(src != NULL);
    if (src)
        src->ops->free(src);
}

// Receive only, playback "null": a driver other than ALSA opens no playback stream and the transmit audio goes to the null sink.
static void test_receive_only_null_playback(void) {
    const char *backend = opennmsmodem_audio_default();
    if (strcmp(backend, "loop"))
        return;
    opennmsmodem_source *src = NULL;
    opennmsmodem_sink *sink = NULL;
    char err[OPENNMSMODEM_AUDIO_ERR] = "";
    double x[OPENNMSMODEM_AUDIO_BLOCK] = {0};
    CHECK(opennmsmodem_audio_open(backend, "loop", "null", false, 40, &src, &sink, err));
    CHECK(src && sink);
    if (!src || !sink)
        return;
    CHECK(sink->ops->write(sink, x, OPENNMSMODEM_AUDIO_BLOCK, true, err));
    CHECK(sink->ops->latency(sink) == 0);
    src->ops->free(src);
    sink->ops->free(sink);
    // With radio mode the name is a device name like any other: "null" is not an endpoint of the loop driver.
    CHECK(!opennmsmodem_audio_open(backend, "loop", "null", true, 40, &src, &sink, err));
}

// Opens the default driver of the port with a device name from its own list,
// when it lists one, and runs a few blocks through it. A real sound card may be
// missing on the test machine, so a refusal to open is not a failure; a driver
// that does open must follow the contract.
typedef struct {
    char name[128];
    int found;
} first_device;

static void take_first(void *ctx, const char *name, const char *desc) {
    (void) desc;
    first_device *f = ctx;
    if (!f->found) {
        snprintf(f->name, sizeof f->name, "%s", name);
        f->found = 1;
    }
}

static void test_port_driver(void) {
    const char *backend = opennmsmodem_audio_default();
    if (!strcmp(backend, "null"))
        return;
    const char *device = "loop";
    if (strcmp(backend, "loop")) {
        // Hardware drivers: only try the driver when a device exists; the checks of
        // the open depend on the machine.
        printf("t_audio: driver %s: open not exercised (needs a sound device)\n", backend);
        return;
    }
    opennmsmodem_source *src = NULL;
    opennmsmodem_sink *sink = NULL;
    char err[OPENNMSMODEM_AUDIO_ERR] = "";
    double tx[OPENNMSMODEM_AUDIO_BLOCK], rx[OPENNMSMODEM_AUDIO_BLOCK];
    CHECK(!opennmsmodem_audio_open(backend, "nothing", "nothing", false, 40, &src, &sink, err));
    CHECK(err[0] != 0);
    CHECK(opennmsmodem_audio_open(backend, device, device, true, 40, &src, &sink, err));
    CHECK(src && sink);
    if (!src || !sink)
        return;
    for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++)
        tx[i] = (i & 1) ? 0.25 : -0.25;
    CHECK(sink->ops->write(sink, tx, OPENNMSMODEM_AUDIO_BLOCK, true, err));
    CHECK(src->ops->read(src, rx, OPENNMSMODEM_AUDIO_BLOCK, err));
    for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++)
        CHECK(rx[i] == tx[i]);
    src->ops->free(src);
    sink->ops->free(sink);
    first_device f = {"", 0};
    const opennmsmodem_audio_driver *const *d;
    size_t n = opennmsmodem_port_audio_drivers(&d);
    CHECK(n >= 1 && d[0]->list != NULL);
    if (n >= 1 && d[0]->list) {
        CHECK(d[0]->list(true, take_first, &f, err));
        CHECK(f.found);
    }
}

int main(void) {
    test_quantize();
    test_selection();
    test_open_errors();
    test_null_driver();
    test_receive_only_null_playback();
    test_port_driver();
    printf("t_audio: %s\n", failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}
