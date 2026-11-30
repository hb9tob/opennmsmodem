# opennmsmodem GUI — VARA HF / VARA FM style console

A light-theme operator console for **opennmsmodem**. The same window works in **HF** and **FM** mode (switch at the top),
and it talks to opennmsmodem through the VARA host protocol: command port (default 8300) and data port (8301).

It is written in Python with **tkinter**, and uses **CustomTkinter** when that package is installed.
The **Orbitron** font is bundled in `fonts/` and is loaded for the GUI process only — nothing is installed system-wide.

## Run

```sh
# from the opennmsmodem project folder
cmake -B build && cmake --build build          # builds ./build/opennmsmodem
python3 gui/opennmsmodem_gui.py                        # optional: pip install -r gui/requirements.txt
```

The GUI looks for `opennmsmodem` in this order: the path set in *Modem → Settings*, the `PATH`, then `../build/opennmsmodem`
(relative to the `gui/` folder).

Requirements: Python 3.9+ with tkinter (`sudo apt install python3-tk` on Debian/Ubuntu).
opennmsmodem runs on Linux (ALSA, PulseAudio or PipeWire) and on Windows 7 or later (WASAPI; the installer made by `make_windows_installer.sh` installs the program, this GUI and the Python it needs; the GUI then offers the `wasapi` audio backend, leaves the capture device empty for the default endpoint, hides the Linux-only `gpio` PTT driver, and finds the program in `../bin`). The GUI can also run on macOS and connect to
a opennmsmodem on another machine (for example a Raspberry Pi) through an SSH tunnel:

```sh
ssh -L 8300:127.0.0.1:8300 -L 8301:127.0.0.1:8301 USER@HOST
```

Then set the port in *Modem → Settings* and use *Modem → Connect to modem host*. The address is not a setting: it stays `127.0.0.1` (loopback), which is the address the SSH tunnel above opens on this computer. opennmsmodem refuses a non-loopback address unless it is started with `--allow-remote-unauthenticated`, and the GUI never passes that flag.

## What is on the screen

| Area | Controls |
|---|---|
| Top bar | Mode **HF / FM**, engine, host and link LEDs |
| Station | My call, remote call, VIA digipeaters (FM), bandwidth (HF 500/2300/2750 · FM narrow/wide), retries, compression |
| Operation | **Switches**: LISTEN, CHAT, CWID (HF), IGNOREKISSDCD |
| Transmit | Drive (−30…0 dB, `DRIVELEVEL`), TUNE toggle (stops by itself after 60 s), CQ frame |
| Status | BUSY, PTT, BUFFER, SN, BITRATE, REMOTE, the **DATA/ACK/IDLE/NACK/BREAK/REQ/QRT** lamps and the **VU, CPU, AFC, S/N** meters |
| Monitor | Status lines, commands sent, received data; chat entry at the bottom |
| Modem → Settings | **opennmsmodem EXTRAS**: FM digipeater (`--digi`), audio recording (`--record`), log file (`--log`), with their files |
| Modem → Settings | **ADVANCED PROGRAM OPTIONS**: KISS persistence (`--persistence`, 0 to 1), CPU of the audio loop (`--cpu`), user of the host ports (`--host-uid`, a number or `any`), emulated version (`--emulate-version` A.B.C, HF from 4.9.0, FM from 4.4.0), PID file (`--pidfile`) and, only when the program is a registered build, the registered speeds (`--registered`) and the offered HF level (`--offer-level`, 1 to 17). An empty field leaves the program's default. The address and `--allow-remote-unauthenticated` are never settings |
| Engine log | Raw output of opennmsmodem |

Buttons: CONNECT, DISCONNECT, ABORT, START MODEM, STOP MODEM. Settings are saved to
`~/.config/opennmsmodem_gui/settings.json`, written atomically (temporary file in the same folder, then a rename) with
permissions `0600`. On load, a value is accepted only when its type matches the field exactly (a JSON `true` is not a number),
the enumerated fields (mode, bandwidth, FM mode, compression, audio system) hold an allowed value, and text values contain no
CR, LF or NUL and are at most 4096 characters long. Numeric fields must lie in their range (port 1–65534, KISS port 0–65535 with 0 for off,
retries 1–255, drive −30…0 dB, TX buffer 30–500 ms, PTT lead and tail 0–1000 ms, PTT limit 1–120 s, RT priority 0–99). The address must be an IP address
or a host name, and the callsign, digipeater, folder and file fields must not start with `-`, because the value would be read as an option of opennmsmodem.
Any other value is ignored and the default is used. The settings dialog uses the same ranges: a dialog with an invalid value shows the error and
changes nothing, and the settings are saved only when all of them are valid.

## Indicators, meters and footer (real values)

Like the VARA HF / FM console, the status panel shows the modem's activity in real time. Every value comes from opennmsmodem;
nothing is simulated:

| Element | Source in opennmsmodem | Meaning |
|---|---|---|
| **DATA, ACK, IDLE, NACK, BREAK, REQ, QRT** lamps | `IND <name>` line, one per control or data frame sent or received | The lamp is lit for 0.8 s after each event. ACK covers acknowledgements and connect replies; REQ covers acknowledge and connect requests. |
| **VU · RX LEVEL** | `METER VU <dBFS>` | RX audio level since the last report, ten times a second. Green is the normal working zone, red means overdriven. |
| **CPU** | `METER CPU <percent>` | CPU load of the opennmsmodem process over the last second. |
| **AFC** | `METER AFC <Hz>` | HF frequency correction. The needle should stay near the centre. |
| **S/N** | `SN <dB>` (and `METER SN`) | Signal to noise ratio reported by the peer during an ARQ session. `--` when there is no report, or when the value is not a finite number (for example `abc`, `nan` or `1e999`). |
| **Footer** | session data | The bottom status line shows the mode and bandwidth, call, engine and host state, link state, and RX/TX byte counts. The meters and indicators above are shown in their own panels. |

The `METER`, `IND`, `CONST`, `TXCONST`, `SPECTRUM` and `TXSPECTRUM` lines are extensions for the GUI. They are not echoed to the engine log, and clients that only know the
original VARA responses ignore them.

### Live displays: constellation, spectrum and bitrate

The **LINK DISPLAYS** column at the right of the window shows what the modem receives and what it sends. The title of the constellation and of the spectrum ends with the direction in colour: **RECEIVE** in blue, **TRANSMIT** in dark orange.

| Display | Source in opennmsmodem | What is drawn |
|---|---|---|
| **CONSTELLATION** | `CONST <level> <bps> <snr> <n> <i q …>` (received) and `TXCONST <level> <bps> nan <n> <i q …>` (sent) | The equalised symbols of the last received frame, or, from the moment the modem sends a frame until PTT drops, the symbols of the frame sent (dark orange dots; the caption has no SNR), on the I/Q axes with the unit circle. Up to 64 symbols are sent per frame, spread evenly over the frame. The colour follows the frame SNR as VARA draws it: green good, white fair, yellow weak, red poor. The caption gives the constellation size (for example 16 points, 4 bit/symbol), the frame SNR and the speed level. |
| **SPECTRUM (audio, 0-3 kHz)** | `SPECTRUM <n> <dB …>` ten times a second (blue trace), `TXSPECTRUM <n> <dB …>` instead of it while the transmitter is keyed (dark orange trace) | The averaged spectrum of the received audio, or of the audio sent while transmitting: a Hann-windowed 2048-point FFT of 48 kHz audio (23.4 Hz per bin), averaged over time, from 0 Hz to 3 kHz, in dB relative to full scale (0 dB at the top, −120 dB at the bottom). The caption gives the strongest bin: its frequency and level, or *no signal* when the audio is at the floor. The public VARA material does not describe a spectrum view, so the layout is the usual one of an audio spectrum analyser. |
| **BITRATE (real time, bps)** | `BITRATE (level) <bps> bps TX` or `RX` | The net bitrate of each frame sent (blue) or received (green) over the last 120 seconds. A step is held until the next frame or for 12 seconds at most, so a pause in the traffic shows as a gap. |

The constellation clears on DISCONNECTED and when the modem stops. The spectrum follows the audio, so it stays live while the link is idle and clears when the modem stops. A frame without a constellation (FSK speeds on HF) leaves the
constellation empty and says so. The `CONST` line is sent on the command port only when the frame has symbols; the engine log
does not show it. The VARA documentation describes the constellation colours and the I/Q plot; it does not document a bitrate
graph, so that display plots the `BITRATE` values that opennmsmodem reports.

The pure logic (parsing, scaling, history, spectrum peak) is in `modem_stats.py` and has no tkinter dependency. The drawing
is in `displays.py`.

## Notes

* **Mode changes** while the modem runs ask whether to restart it. The mode and the extras are applied at start-up.
* **Bandwidth** (HF) is sent as `BW500/BW2300/BW2750` and only while the link is idle, as VARA requires.
* **Receive only**: with radio mode off, opennmsmodem gets the `null` playback (the transmit audio is discarded), so the GUI can never key a transmitter by accident.
* **Dialogs**: messages and questions (errors, warnings, Yes/No) are drawn with the console's own widgets, so they look like the rest of the window. The file choosers and the menu bar are the system's own. An error from the modem process is shown after the event loop has run, so the monitor and the status keep updating while the dialog is open.
* **Start/stop safety**: STOP sends SIGINT, which lets opennmsmodem release the transmitter. When opennmsmodem has not exited 10 seconds later it is killed. Closing the window sends TUNE OFF and ABORT when tuning or linked, waits up to 2 seconds for the queued commands, stops opennmsmodem the same way (killed after 10 seconds, and the window closes at the latest 3 seconds after that), and then closes. A second close request is ignored.
* The GUI refuses to start opennmsmodem when the command port, the data port (command port + 1) or the KISS port (when it is not 0) is already in use.
* **Bounded buffers**: each line of opennmsmodem output is cut at 4096 characters, and at most 5000 output items wait for the GUI; when the queue is full the oldest item is dropped. A line from the command port is cut at 4096 bytes. The bitrate history keeps at most 2000 samples.
* **Host connection without waiting**: each socket has a writer thread, so the window never waits for the modem to read. Commands and chat text are queued (at most 256 items per socket); when the modem stops reading and the queue is full, the command is not sent and the monitor says so. A chat message is at most 4096 bytes. Events from the modem host are queued for the window (at most 2048); when the window falls behind, the reading pauses and TCP flow control holds the modem back, so memory stays bounded.
* **Robust event loop**: every host or modem line is handled on its own, so a malformed line cannot stop the console. A failure is written to the monitor as a traceback (red), at most once per second, and the console keeps updating.
* **Line limits**: `CONST` lines with more than 64 symbols, bits per symbol outside 0 to 8, levels above 999, SNR above 200 dB or coordinates above 1000 are ignored. `BITRATE` lines above 10 Mbit/s are ignored. A `CONNECTED` line with fewer than three words is accepted: one callsign is shown as the remote station, none leaves the remote empty.
* **Errors when saving**: a settings file or a saved monitor that cannot be written is reported in a dialog, and the GUI keeps running with the settings it has.
* **Connections**: each connection has its own number, and events of a connection that was closed are dropped. Reconnecting starts the UTF-8 decoder clean, and the tuning state ends when the host is lost or the modem exits, as the modem stops its tone then.
* **Modem silent**: opennmsmodem sends `IAMALIVE` every 60 seconds. When the host has sent nothing for 150 seconds the host LED shows SILENT and the monitor reports it once; the connection is kept and the user decides whether to reconnect. There is no automatic reconnect.
* **Build of opennmsmodem**: the program may be built with only some modems (`mainmodem/mainmodem_config.h`). The GUI runs `opennmsmodem --features` for the program it found (the answer is kept until the file changes) and offers only what the build has: the HF and FM mode buttons of a modem that is missing are disabled, a saved mode that the build lacks is replaced by the first mode it has. *Modem → Settings* shows the build as *Built with* (for example `HF, FM`), the monitor shows it when the program starts, and a start with a mode the build lacks is refused with a message that names the build. A program that cannot answer `--features` is taken as built with everything. The same answer has a `gui:` line: a program built with `USE_GUI=0` (a stand-alone service) has no `NMSGUI` command and sends none of the `METER`, `IND`, `CONST`, `TXCONST`, `SPECTRUM` and `TXSPECTRUM` lines, so the monitor warns that the displays stay empty; the call controls, the host data and the VARA lines still work.
* **Transmitter**: radio mode asks for a one-time confirmation, given when the setting is saved. The PTT driver is chosen in the settings: **vox** (`--ptt vox`, the default), **rts**, **dtr**, **cm108**, **gpio** or **rigctld** (the drivers of the PTT port of the program; the **PTT argument** is the text after the colon of `--ptt`: a device such as `/dev/ttyUSB0` or `COM3`, a USB id such as `0d8c:013c`, `HOST:PORT`) or **mock** (`--ptt mock[:FILE]`), a stand-in for a PTT line that drives no hardware and records every keying to the log or to the file given as the argument. A driver that the program was not built with is refused by the program, and the refusal appears in the monitor.
* **Files**: a recording that is enabled replaces the file it finds, and the GUI asks before it starts. The log file is appended to, so the GUI asks before it starts when the log file is larger than 100 MB. The settings dialog shows the size of both files.
* **Settings versions**: the settings file has a `schema` number (currently 9). A file of an older version is migrated when it is read (version 4 stores the PTT time-out as 0 for opennmsmodem's default of the mode, 90 s on HF and 30 s on FM, so a stored 30, the former default, becomes 0); version 6 adds the advanced program options and version 7 the PTT driver (`ptt`, `ptt_mock_file`), whose defaults change nothing; version 8 drops the keys of settings that no longer exist; version 9 stores the text after the colon of `--ptt` for every driver in `ptt_arg` (the former `ptt_mock_file` of the mock driver becomes `ptt_arg`). Settings that were ignored or reset are written to the monitor when the GUI starts.
* **Peer check**: after the connection to the host port, the window sends `VERSION` alone and waits 5 seconds for a reply starting with `VERSION VARA`. Until then no station state, callsign or chat text is sent. A reply of another kind, or no reply, disconnects the host. This checks the VARA host protocol only: a different program that speaks the same protocol passes the check, so the port must still be protected by the operating system (the default is the loopback address).
* **Program confirmation**: the GUI logs the absolute path of the opennmsmodem program it starts. A program that differs from the one confirmed last time (or the first one) needs a yes in a dialog; the confirmed path is saved in the settings. A refused program is not started.
* **Interop bench**: `tests/interop/` runs this GUI beside every opennmsmodem station of the interoperability tests (see "The GUI in every test" in its README) and checks after each case that the window handled every line and byte the modem sent and shows the modem's link state.
* **Tests and CI**: `python3 -m unittest discover -s tests` runs the logic tests and, where a display is available, a window smoke test. `.github/workflows/gui.yml` runs them on Python 3.9 and 3.14, checks that the sources need no later version than 3.9, and checks the translations.
* **Dependencies**: `requirements.txt` pins exact versions with SHA-256 hashes (CustomTkinter 5.2.2 with its two dependencies). The settings folder is created with mode `0700`.
* **Choice boxes**: every drop-down list is read-only, so only its listed values can be chosen. The capture and playback device boxes in *Modem → Settings* accept typed names, because a device can be named without a scan. Each value read from a box is checked: a value outside its list keeps the previous setting, and the settings dialog refuses to save an audio backend outside its list.
* **Device scan**: *Scan* runs `opennmsmodem --list-devices` in the background, with the button disabled until it finishes (at most 20 seconds), and then shows one summary of the devices found. The devices are also listed without a click when the dialog opens and whenever another audio backend is chosen (no message is shown then). With ALSA the list holds the devices named by the ALSA configuration and every device of every sound card the kernel reports (`plughw:CARD=…,DEV=…` and `hw:CARD=…,DEV=…`).
* **Command safety**: a command that contains CR, LF or NUL is not sent and an error is written to the monitor, so a stored value can never add a second host command.

## Scale (normal and high-dpi displays)

The **SCALE** selector at the top right of the main window sets the scale: `auto`, `100%`, `125%`, `150%`,
`175%`, `200%`, `250%` or `300%`. The change applies immediately: the window is rebuilt at the new size, and the
monitor and engine log keep their text, colours, link state and modem state.

`auto` (the default) uses the screen's dots per inch: 96 dpi is 100 %, 192 dpi is 200 %. The choice is saved in
the settings file, and every start uses the last scale chosen in the window, whatever the environment says. Only
while the selector is `auto` does an environment variable set the scale at start-up:

```sh
OPENNMSMODEM_GUI_SCALE=1.5 python3 gui/opennmsmodem_gui.py
```

With plain tkinter a scale change rebuilds the window at once. With CustomTkinter the new scale (and a new language) is saved and applies the next time the GUI starts, because CustomTkinter widgets cannot be rebuilt while the window is open; the GUI says so in a message.

The window and the installer shortcuts use the icon in `gui/icons/` (`opennmsmodem.svg` source, `opennmsmodem.png`, multi-size `opennmsmodem.ico`).

At start-up and after every scale change, the window is sized to show all components. It is capped to the
screen; when the layout is larger than the screen, the body scrolls and a scrollbar appears. Measured on
1920×1080 the whole layout is visible at 100 %, 125 % and 150 %; on 2560×1440 up to about 200 %. Larger scales on
smaller screens need scrolling. On Windows the GUI declares per-monitor DPI awareness, so text stays sharp on scaled displays. Both widget
paths (CustomTkinter and plain tkinter) scale the same way.

Every indicator, meter value and display caption reserves the width of the longest text it can show (in the language and at the scale in use), and the title of the window the width of the wider of `HF` and `FM`. A new value, state or mode therefore never moves the other components. Only the left edge of the right-aligned meter values follows its text.

## Language (English and Español)

The **LANGUAGE** selector at the top right of the main window switches the whole window: menus, captions, dialogs and the
messages the GUI writes to the monitor. The change applies at once, as the scale does, and the monitor keeps its text.
The choice is saved in the settings file the moment it is made, also when it is the language already shown, and is used at every start. A language or scale in the file that cannot be used (a scale outside 75 % to 400 %, a malformed language code) is reset and reported in the monitor. When no language is saved, the GUI uses the system language if it has a
translation (Spanish for `es` locales such as `es_AR`), and English otherwise.

The modem's own output is not translated: the engine log, the VARA command names (LISTEN, CHAT, CWID, ...), the lines
the modem sends and the values such as `narrow`/`wide` or `TEXT` are shown as they are, because they are the words
opennmsmodem and VARA use.

### Adding a language

Every language is one Python file in `gui/i18n/`: `en.py` (English, the reference) and `es.py`. To add one, for example French:

1. Copy `i18n/en.py` to `i18n/fr.py`.
2. Set `NAME = "Français"`, the name shown in the selector, written in that language.
3. Translate the values in `STRINGS`. Keep the keys as they are and keep the `{name}` placeholders in the texts.
4. Run `python3 -m i18n.check` in the `gui` folder. It lists the keys still missing and any placeholder that does not
   match English.

Nothing else has to change: the new file is found automatically and appears in the selector after a restart. A key that
is missing shows the English text. A language file that cannot be loaded (for example one with a syntax error) is
skipped, and `python3 -m i18n.check` reports it.

## Without CustomTkinter

Set `OPENNMSMODEM_GUI_NO_CTK=1` to force the plain tkinter widgets. Both paths use the same palette and the Orbitron font.

## Files

| File | Role |
|---|---|
| `opennmsmodem_gui.py` | Entry point |
| `main_window.py` | Operator console (VARA HF / FM layout, switches, monitor) |
| `settings_dialog.py` | Modem settings: program, audio, PTT, ports, opennmsmodem EXTRAS and file locations |
| `nms_host.py` | VARA host client (command and data ports) |
| `modem_proc.py` | Builds the opennmsmodem command line and runs the process |
| `settings.py` | Settings model and JSON storage |
| `ui_toolkit.py` | Widget layer (CustomTkinter or tkinter, light palette) |
| `displays.py` | Constellation, spectrum and bitrate graph (tkinter canvases) |
| `modem_stats.py` | Parsing, value limits and history of the `CONST`, `TXCONST`, `SPECTRUM`, `TXSPECTRUM` and `BITRATE` lines (no tkinter) |
| `orbitron_font.py` | Registers the bundled Orbitron fonts for this process |
| `i18n/` | Translations: one file per language (`en.py`, `es.py`), the lookup `t()` and `check.py` |
| `fonts/` | Orbitron TTF files and the SIL Open Font License (`OFL.txt`) |

## Visual match with VARA

The layout follows the VARA HF / FM console (mode, station, operation and transmit controls, monitor, status LEDs and the
VARA command set). The original VARA program and its screenshots were not available while this GUI was written, so pixel
identity with the original cannot be guaranteed; adjust colours and positions in `ui_toolkit.py` and `main_window.py`
after comparing with a real VARA window.

## Font license

Orbitron is copyright 2018 The Orbitron Project Authors (https://github.com/theleagueof/orbitron), released under the SIL Open Font License 1.1 (see `fonts/OFL.txt`).
