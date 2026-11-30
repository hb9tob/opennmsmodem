# Windows PTT port

The drivers that key a transmitter on Windows (MinGW-w64), written against the contract in
[`../opennmsmodem_port_ptt.h`](../opennmsmodem_port_ptt.h). They use Win32, SetupAPI and Winsock; no extra package is needed.

| Driver | `--ptt` value | How it keys |
|---|---|---|
| `rts` | `rts:COMn[:inv]` | Raises the RTS line of the serial port (`EscapeCommFunction`); DTR is held low |
| `dtr` | `dtr:COMn[:inv]` | Raises the DTR line of the serial port; RTS is held low |
| `cm108` | `cm108:VID:PID[:GPIO]` or `cm108:\\?\hid#...[:GPIO]` | Writes the HID output report that drives a GPIO pin of a CM108, CM109 or CM119 USB sound chip |
| `rigctld` | `rigctld[:HOST:PORT]` | Sends `T 1` and `T 0` to Hamlib's `rigctld` over TCP (default `127.0.0.1:4532`) |

```bat
opennmsmodem.exe ... --radio --ptt rts:COM3
opennmsmodem.exe ... --radio --ptt dtr:COM12:inv
opennmsmodem.exe ... --radio --ptt cm108:0d8c:013c
opennmsmodem.exe ... --radio --ptt rigctld:127.0.0.1:4532
```

## Serial lines (`rts`, `dtr`)

- `COMn` is the name in the device manager; the `\\.\` prefix that numbers above 9 need is added by the driver (a name that
  already starts with `\` is used as it is). The port is opened exclusively: no other program can use it at the same time.
- The port is configured 8N1 without flow control (`RTS_CONTROL_DISABLE`, `DTR_CONTROL_DISABLE`) so that the lines belong to the
  program. The line named by the driver is high while the transmitter is keyed; the other line is held low. `:inv` inverts the
  keyed line.
- When the program ends the serial driver of Windows normally lowers the lines as the handle closes, so the transmitter is released.

## CM108 (`cm108`)

- `VID:PID` are the USB ids in hexadecimal (the device manager shows them in the hardware ids, `USB\VID_0D8C&PID_013C`). The
  HID interfaces that are present are listed and the first whose path holds `vid_0d8c&pid_013c` and accepts the report is used;
  the id is stable across reboots and USB ports, unlike a COM number.
- `GPIO` is 1 to 4 (default 3); the pin is high while the transmitter is keyed.
- The pin keeps its level when the program ends abnormally: see the table in [`../README.md`](../README.md).

## rigctld (`rigctld`)

Same as on Linux: connection within 500 ms, an answer waited for 300 ms, at most one reconnection a second, and the last command
stays in force when the program disappears.

| File | Contents |
|---|---|
| `port_ptt_windows.c` | The table of drivers |
| `ptt_serial_windows.c` | `rts` and `dtr` |
| `ptt_cm108_windows.c` | `cm108` |
| `ptt_rigctld_windows.c` | `rigctld` |
| `ptt_windows.h` | The entries of the drivers, shared by the files of the port |

This port is cross-compiled with MinGW-w64 and compiles without warnings; it has not been run on Windows or against real
hardware.
