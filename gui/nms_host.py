"""Client of the VARA host interface served by opennmsmodem.

Command port (default 8300) carries CR-terminated text; data port (command port + 1) carries the link payload.
Each socket has a reader thread that posts events to a queue the GUI drains. An event is a tuple
(kind, payload, session), where session is the number the client was created with, so the GUI can drop the events of a
connection it has closed:

    ("host_state", "connected" | "disconnected")
    ("line", text)          one status or response line from the command port
    ("data", bytes)         payload bytes from the data port
    ("error", message)

Each socket also has a writer thread that sends the items queued by send_cmd and send_data, so the GUI thread never
waits for the network. Both queues are bounded: when the modem stops reading, send_cmd and send_data return False.
The event queue is bounded too: when the GUI falls behind, the reader threads wait, and TCP flow control slows the
modem instead of letting the GUI's memory grow.

A command-port line longer than CMD_LINE_MAX bytes is cut at that length and the rest of it is discarded.
When either socket is lost, or close() is called, both sockets are shut down and closed.
"""

import queue
import socket
import threading
import time

from i18n import t

CMD_LINE_MAX = 4096       # Longest command-port line kept, in bytes. The rest of a longer line is discarded.
CMD_FORBIDDEN = (b"\r", b"\n", b"\0")   # Bytes that must never appear inside one outgoing command.
DATA_SEND_MAX = 4096      # Largest chat message sent on the data port, in bytes, including its CR.
DATA_RECV_CHUNK = 16384   # Bytes read from the data port at a time; one event carries at most this many bytes.
SEND_QUEUE_MAX = 256      # Items waiting to be written to one socket.
EVENTS_MAX = 2048         # Events waiting for the GUI.
EVENT_PUT_WAIT_S = 0.5    # How long a reader thread waits for room in the event queue before it checks for closing.


class HostClient:
    def __init__(self, addr, port, events, connect_timeout=45.0, session=0, alive=None):
        self.addr = addr
        self.port = int(port)
        self.events = events
        self.connect_timeout = connect_timeout
        self.session = session
        self.alive = alive        # Optional callable; when it returns False the connection attempts stop at once.
        self._cmd = None
        self._data = None
        self._cmd_out = None      # Outgoing items for the command socket, written by its writer thread
        self._data_out = None     # Outgoing items for the data socket, written by its writer thread
        self._closing = False
        self._lost_once = False
        self._lost_lock = threading.Lock()  # Guards _lost_once, the socket references and the outgoing queues.

    @staticmethod
    def _close_socket(sock):
        try:
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            sock.close()
        except OSError:
            pass

    @property
    def connected(self):
        return self._cmd is not None

    def start(self):
        threading.Thread(target=self._run, name="nms-host", daemon=True).start()

    def _open_pair(self):
        cmd = socket.create_connection((self.addr, self.port), timeout=2)
        try:
            data = socket.create_connection((self.addr, self.port + 1), timeout=2)
        except OSError:
            cmd.close()
            raise
        return cmd, data

    def _run(self):
        deadline = time.monotonic() + self.connect_timeout
        pair = None
        last_error = None
        while pair is None and not self._closing:
            try:
                pair = self._open_pair()
            except OSError as e:
                last_error = e
                if time.monotonic() > deadline or (self.alive is not None and not self.alive()):
                    break
                time.sleep(0.3)
        if pair is None:
            if not self._closing:
                self._post(("error", t("err.host_unreachable", addr=self.addr, port=self.port, error=last_error)))
                self._post(("host_state", "disconnected"))
            return
        cmd, data = pair
        cmd.settimeout(None)
        data.settimeout(None)
        cmd_out = queue.Queue(maxsize=SEND_QUEUE_MAX)
        data_out = queue.Queue(maxsize=SEND_QUEUE_MAX)
        with self._lost_lock:
            adopted = not self._lost_once
            if adopted:
                self._cmd, self._data = cmd, data
                self._cmd_out, self._data_out = cmd_out, data_out
        if not adopted:
            self._close_socket(cmd)
            self._close_socket(data)
            return
        self._post(("host_state", "connected"))
        threading.Thread(target=self._read_cmd, args=(cmd,), daemon=True).start()
        threading.Thread(target=self._read_data, args=(data,), daemon=True).start()
        threading.Thread(target=self._write, args=(cmd, cmd_out, t("err.cmd_closed")), daemon=True).start()
        threading.Thread(target=self._write, args=(data, data_out, t("err.data_closed")), daemon=True).start()

    def _post(self, item):
        """Puts an event in the GUI queue. Waits for room while the client is open. Once closing, it never waits:
        the event is placed if there is room and dropped otherwise, so close() cannot block the GUI thread."""
        item = (*item, self.session)
        while not self._closing:
            try:
                self.events.put(item, timeout=EVENT_PUT_WAIT_S)
                return
            except queue.Full:
                pass
        try:
            self.events.put_nowait(item)
        except queue.Full:
            pass

    def _read_cmd(self, sock):
        # Lines end with CR or LF. The pending part of a line never grows beyond CMD_LINE_MAX bytes.
        buf = bytearray()
        overflow = False   # True while the rest of an over-long line is being discarded
        try:
            while True:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                parts = chunk.replace(b"\n", b"\r").split(b"\r")
                last = len(parts) - 1
                for i, part in enumerate(parts):
                    if not overflow:
                        room = CMD_LINE_MAX - len(buf)
                        buf += part[:room]
                        overflow = len(part) > room
                    if i == last:
                        break   # No terminator yet: the tail stays pending.
                    text = buf.decode("utf-8", "replace").strip()
                    buf.clear()
                    overflow = False
                    if text:
                        self._post(("line", text))
        except OSError:
            pass
        self._lost(t("err.cmd_closed"))

    def _read_data(self, sock):
        try:
            while True:
                chunk = sock.recv(DATA_RECV_CHUNK)
                if not chunk:
                    break
                self._post(("data", chunk))
        except OSError:
            pass
        self._lost(t("err.data_closed"))

    def _write(self, sock, outbox, reason):
        """Sends the queued items of one socket in order. A failed send means the connection is lost."""
        try:
            while True:
                item = outbox.get()
                try:
                    if item is None:
                        return
                    sock.sendall(item)
                finally:
                    outbox.task_done()
        except OSError:
            self._lost(reason)

    def commands_sent(self):
        """True when every queued command and chat message has been written to its socket."""
        outboxes = [o for o in (self._cmd_out, self._data_out) if o is not None]
        return all(o.unfinished_tasks == 0 for o in outboxes)

    def _lost(self, reason):
        with self._lost_lock:
            if self._lost_once:
                return
            self._lost_once = True
            socks = (self._cmd, self._data)
            outboxes = (self._cmd_out, self._data_out)
            self._cmd = None
            self._data = None
            self._cmd_out = None
            self._data_out = None
        for sock in socks:
            if sock is not None:
                self._close_socket(sock)
        for outbox in outboxes:
            if outbox is not None:
                try:
                    outbox.put_nowait(None)   # Wakes the writer thread if it is waiting for an item.
                except queue.Full:
                    pass   # A full queue wakes the writer too: its send fails on the closed socket.
        self._post(("host_state", "disconnected"))
        if not self._closing:
            self._post(("error", reason))

    def send_cmd(self, text):
        """Queues one command line. Returns True when it is queued, False when the send queue is full.

        Raises ValueError when the text contains CR, LF or NUL, and OSError when not connected.
        """
        data = text.encode("utf-8", "replace")
        if any(c in data for c in CMD_FORBIDDEN):
            raise ValueError(t("err.cmd_control_chars"))
        outbox = self._cmd_out
        if outbox is None:
            raise OSError(t("err.not_connected"))
        try:
            outbox.put_nowait(data + b"\r")
        except queue.Full:
            return False
        return True

    def send_data(self, payload):
        """Queues a chat payload. Returns True when it is queued, False when the send queue is full.

        Raises ValueError when the payload is longer than DATA_SEND_MAX bytes, and OSError when not connected.
        """
        if len(payload) > DATA_SEND_MAX:
            raise ValueError(t("err.chat_too_long", max=DATA_SEND_MAX))
        outbox = self._data_out
        if outbox is None:
            raise OSError(t("err.data_not_connected"))
        try:
            outbox.put_nowait(payload)
        except queue.Full:
            return False
        return True

    def close(self):
        self._closing = True
        self._lost(t("err.closed_by_user"))
