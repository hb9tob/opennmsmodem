#!/usr/bin/env python3
"""Checks opennmsmodem's command port against VARA HF 4.9.0's recorded replies.

Usage: host_conformance.py OPENNMSMODEM [VECTORS_DIR]

VECTORS_DIR (default: tests/vectors/vara_hf_host next to this script) holds command_replies.json and commands.json
(see NOTICE.md there). opennmsmodem runs as an HF 2300 station on the null audio backend, answering
VERSION as 4.9.0, with MYCALL TEST0. Every "idle" row is sent on its own; the answer, without the lines a modem
sends on its own (BUSY, PTT, IAMALIVE and the like), must be the one VARA gave. A command that keys the transmitter
or changes the drive level, and a row without the CR ending, get a fresh opennmsmodem afterwards, so they do not change
the answers that follow.

Exit status: 0 when every row matches, 1 otherwise, 2 when opennmsmodem cannot be started.
"""

import json
import os
import socket
import subprocess
import sys
import time

# Lines a modem sends without being asked; they are not part of a command's answer.
ASYNC = ("BUSY ", "PTT ", "IAMALIVE", "SN ", "BITRATE", "MISSING SOUNDCARD", "REGISTERED", "UNENCRYPTED", "PENDING",
         "CANCELPENDING", "BUFFER ", "ENCRYPTION", "LINK ")
# Commands after which the next row gets a fresh opennmsmodem.
RESTART = ("CONNECT", "CQFRAME", "TUNE", "PING", "DRIVELEVEL", "SENDID")
MYCALL = "TEST0"


def free_port():
    """A port P with P + 1 free too (opennmsmodem's data port)."""
    for _ in range(50):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        p = s.getsockname()[1]
        s.close()
        t = socket.socket()
        try:
            t.bind(("127.0.0.1", p + 1))
            return p
        except OSError:
            continue
        finally:
            t.close()
    raise RuntimeError("no free pair of ports")


def start(exe):
    """A Modem; a port taken between choosing and binding it means another try."""
    for attempt in range(3):
        try:
            return Modem(exe)
        except RuntimeError:
            if attempt == 2:
                raise


def built_features(exe):
    """The set of features that `exe --features` reports (for example {"hf", "fm"}); empty when it cannot say."""
    try:
        out = subprocess.run([exe, "--features"], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.SubprocessError):
        return set()
    for line in out.splitlines():
        if line.startswith("features:"):
            return {item.strip() for item in line[len("features:"):].split(",") if item.strip()}
    return set()


class Modem:
    """One opennmsmodem process and a command connection to it."""

    def __init__(self, exe):
        self.port = free_port()
        self.proc = subprocess.Popen(
            [exe, "--config", "/dev/null", "--call", "N1CALL", "--audio", "null", "--hf", "2300",
             "--emulate-version", "4.9.0", "--port", str(self.port), "--kiss-port", "off"],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        self.sock = None
        end = time.time() + 10
        while time.time() < end and self.proc.poll() is None:
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=1)
                break
            except OSError:
                time.sleep(0.05)
        if self.sock is None:
            err = self.proc.stderr.read().decode(errors="replace") if self.proc.poll() is not None else ""
            self.close()
            raise RuntimeError("opennmsmodem did not open its command port %d %s" % (self.port, err.strip()))
        self.sock.settimeout(0.05)
        self.read(0.4)
        self.ask(("MYCALL %s\r" % MYCALL).encode())

    def read(self, seconds):
        buf, end = b"", time.time() + seconds
        while time.time() < end:
            try:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                buf += chunk
            except socket.timeout:
                pass
        return [line for line in buf.decode(errors="replace").split("\r") if line]

    def ask(self, data, seconds=0.7):
        self.sock.sendall(data)
        return self.read(seconds)

    def close(self):
        if self.sock:
            self.sock.close()
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def rows(vectors):
    """(sent bytes, accepted answers) of every idle row, each command once."""
    out, seen = [], set()
    with open(os.path.join(vectors, "command_replies.json")) as f:
        for r in json.load(f)["table"]:
            if r["state"] != "idle":
                continue
            reps = r["replies"]
            if len(reps) == 1:
                ok = [[] if reps[0] == "(none)" else reps[0].split(" | ")]
            else:
                ok = [[x] for x in reps]  # answers seen on different runs: any one of them
            out.append((r["sent"].encode(), ok))
            seen.add(r["sent"].encode())
    with open(os.path.join(vectors, "commands.json")) as f:
        d = json.load(f)
    for v in d["vectors"]:
        b = (v["line"] + "\r").encode()
        if v["state"] == "idle" and b not in seen:
            out.append((b, [v["expect"]]))
            seen.add(b)
    for c in d["call_rules"]["valid"]:
        b = ("MYCALL %s\r" % c).encode()
        if b not in seen:
            out.append((b, [["OK"]]))
            seen.add(b)
    for c in d["call_rules"]["invalid"]:
        b = ("MYCALL %s\r" % c).encode()
        if b not in seen:
            out.append((b, [["WRONG", "OK"]]))
            seen.add(b)
    return out


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    exe = sys.argv[1]
    vectors = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "vectors",
                                                                 "vara_hf_host")
    features = built_features(exe)
    if features and "hf" not in features:
        print("skipped: this opennmsmodem is built without the VARA HF modem (features: %s)" % ",".join(sorted(features)))
        return 0
    todo = rows(vectors)
    try:
        m = start(exe)
    except RuntimeError as e:
        print(e)
        return 2
    bad = 0
    try:
        for sent, ok in todo:
            got = m.ask(sent)
            answer = [g for g in got if not g.startswith(ASYNC)]
            if answer not in ok:
                bad += 1
                print("DIFF %-40r VARA %s  opennmsmodem %r" % (sent.decode(errors="replace"), " or ".join(map(repr, ok)), got))
            word = sent.decode(errors="replace").split(" ")[0].strip()
            # A row without the CR ending leaves a partial line in opennmsmodem's buffer: start afresh after it too.
            fresh = word.startswith(RESTART) or not sent.endswith(b"\r")
            if fresh or word == "MYCALL":
                if fresh:
                    m.close()
                    m = start(exe)
                else:
                    m.ask(("MYCALL %s\r" % MYCALL).encode(), 0.3)
    finally:
        m.close()
    print("%d of %d idle rows answered as VARA HF 4.9.0" % (len(todo) - bad, len(todo)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
