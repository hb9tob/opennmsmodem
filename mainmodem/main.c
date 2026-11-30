/// @file main.c
/// @brief Entry point of the stand-alone opennmsmodem program: the VARA-compatible modem with the sound-card radio
///        interface (--iface audio) only.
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

#include "iface.h"
#include "opennmsmodem_common.h"

int main(int argc, char **argv) {
    static const opennmsmodem_iface *const ifaces[] = {&opennmsmodem_iface_audio};
    return opennmsmodem_app_main(argc, argv, ifaces, OPENNMSMODEM_LEN(ifaces));
}
