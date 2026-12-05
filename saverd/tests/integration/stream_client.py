#!/usr/bin/env python3
"""End-to-end test of noctalia-saverd over the pixelStream socket protocol.

usage: stream_client.py <noctalia-saverd> <shader.glsl>

Stdlib only. Any failure exits non-zero; the whole run is bounded by a watchdog
and every child process is killed on the way out.
"""
import array
import mmap
import os
import queue
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

WIDTH, HEIGHT = 320, 180
OVERALL_TIMEOUT_S = 50

MSG_BUFFER, MSG_FRAME = 1, 2
HELLO = struct.pack("<II", 1, 1)
REQUEST = struct.pack("<II", 2, 0)

children = []


class Failure(Exception):
    pass


def check(cond, message):
    if not cond:
        raise Failure(message)


class Saverd:
    def __init__(self, binary, args, tmp, tag):
        self.stderr_path = os.path.join(tmp, f"stderr-{tag}.txt")
        self.stderr_file = open(self.stderr_path, "wb")
        self.proc = subprocess.Popen(
            [binary] + args,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=self.stderr_file,
            text=True,
            bufsize=1,
        )
        children.append(self.proc)
        self.lines = []
        self._queue = queue.Queue()
        self._reader = threading.Thread(target=self._read, daemon=True)
        self._reader.start()

    def _read(self):
        for line in self.proc.stdout:
            self._queue.put(line.rstrip("\n"))
        self._queue.put(None)

    def next_line(self, timeout):
        """Next stdout line, or None on timeout/EOF."""
        try:
            line = self._queue.get(timeout=timeout)
        except queue.Empty:
            return None
        if line is not None:
            self.lines.append(line)
        return line

    def wait_for_line(self, predicate, timeout):
        deadline = time.monotonic() + timeout
        for line in self.lines:
            if predicate(line):
                return line
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return None
            line = self.next_line(remaining)
            if line is None:
                return None
            if predicate(line):
                return line

    def drain(self):
        while True:
            try:
                line = self._queue.get_nowait()
            except queue.Empty:
                return
            if line is not None:
                self.lines.append(line)

    def wait_exit(self, timeout):
        try:
            return self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def diagnostics(self):
        self.stderr_file.flush()
        try:
            with open(self.stderr_path, "r", errors="replace") as f:
                err = f.read()
        except OSError:
            err = ""
        return f"stdout: {self.lines!r}\nstderr: {err!r}"


class Client:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        self.sock.settimeout(5)
        self.sock.connect(path)
        self.buffers = {}  # id -> mmap
        self.sock.send(HELLO)

    def request(self):
        self.sock.send(REQUEST)

    def recv_message(self):
        fds = array.array("i")
        data, ancdata, _flags, _addr = self.sock.recvmsg(64, socket.CMSG_SPACE(4 * 4))
        for level, kind, payload in ancdata:
            if level == socket.SOL_SOCKET and kind == socket.SCM_RIGHTS:
                fds.frombytes(payload[: len(payload) - (len(payload) % fds.itemsize)])
        return data, list(fds)

    def next_frame(self):
        """Reads messages until a FRAME arrives; returns the frame's buffer id."""
        for _ in range(8):
            data, fds = self.recv_message()
            check(len(data) >= 8, f"short message: {data!r}")
            kind = struct.unpack_from("<I", data)[0]
            if kind == MSG_BUFFER:
                check(len(data) == 16, f"BUFFER has {len(data)} bytes")
                _, bid, w, h = struct.unpack("<IIII", data)
                check(len(fds) == 1, f"BUFFER carried {len(fds)} fds")
                check(bid <= 3, f"buffer id {bid} out of range")
                check((w, h) == (WIDTH, HEIGHT), f"BUFFER size {w}x{h}")
                check(os.fstat(fds[0]).st_size >= w * h * 4, "memfd smaller than w*h*4")
                self.buffers[bid] = mmap.mmap(fds[0], w * h * 4, prot=mmap.PROT_READ)
                os.close(fds[0])
            elif kind == MSG_FRAME:
                check(len(data) == 8, f"FRAME has {len(data)} bytes")
                check(not fds, "FRAME carried fds")
                bid = struct.unpack("<II", data)[1]
                check(bid in self.buffers, f"FRAME for unknown buffer {bid}")
                return bid
            else:
                raise Failure(f"unexpected message type {kind}")
        raise Failure("no FRAME after 8 messages")

    def pixels(self, bid):
        return self.buffers[bid][:]

    def close(self):
        for m in self.buffers.values():
            m.close()
        self.sock.close()


def kill_children():
    for p in children:
        if p.poll() is None:
            p.kill()
    for p in children:
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            pass


def on_alarm(_signum, _frame):
    raise Failure(f"overall timeout of {OVERALL_TIMEOUT_S}s exceeded")


def run(binary, shader, tmp):
    sock_path = os.path.join(tmp, "s.sock")
    base_args = ["--only", shader, "--size", f"{WIDTH}x{HEIGHT}", "--socket", sock_path,
                 "--audio", "synthetic"]

    first = Saverd(binary, base_args, tmp, "first")
    ready = first.wait_for_line(lambda l: l.startswith(("ready ", "fatal ")), 10)
    check(ready == f"ready {WIDTH}x{HEIGHT}",
          f"expected 'ready {WIDTH}x{HEIGHT}', got {ready!r}\n{first.diagnostics()}")
    item = first.wait_for_line(lambda l: l.startswith("item "), 10)
    check(item == "item shader plasma", f"expected first item line, got {item!r}")
    check(first.lines.index(ready) < first.lines.index(item), "item line before ready line")
    print("ok: ready + first item")

    client = Client(sock_path)

    # handshake: HELLO, REQUEST -> BUFFER (+fd) then FRAME
    client.request()
    id_a = client.next_frame()
    px = client.pixels(id_a)
    check(len(px) == WIDTH * HEIGHT * 4, "buffer size")
    check(len(set(px[0::4])) > 4 or len(set(px[1::4])) > 4, "pixels are uniform")
    check(set(px[3::4]) == {255}, "alpha is not 255 everywhere")
    print("ok: handshake delivers a non-uniform frame")

    # second REQUEST -> the other buffer
    client.request()
    id_b = client.next_frame()
    check(id_b != id_a, f"second frame reused buffer {id_a}")
    print("ok: second frame uses the other buffer")

    # a current-item file next to the socket
    with open(os.path.join(tmp, "current")) as f:
        check(f.read() == "plasma\n", "current file content")

    # second instance on the same socket
    second = Saverd(binary, base_args, tmp, "second")
    code = second.wait_exit(2)
    check(code == 4, f"second instance exit code {code!r} (want 4)\n{second.diagnostics()}")
    check(os.path.exists(sock_path), "second instance removed the live socket")
    client.request()
    id_c = client.next_frame()
    check(id_c == id_a, f"expected buffer {id_a} again, got {id_c}")
    print("ok: second instance exits 4, first keeps streaming")

    # SIGUSR1 -> another item line (frames must flow for the fade to progress)
    first.drain()
    before = sum(1 for l in first.lines if l.startswith("item "))
    first.proc.send_signal(signal.SIGUSR1)
    deadline = time.monotonic() + 10
    while True:
        first.drain()
        if sum(1 for l in first.lines if l.startswith("item ")) > before:
            break
        check(time.monotonic() < deadline, f"no new item line after SIGUSR1\n{first.diagnostics()}")
        client.request()
        client.next_frame()
    new_items = [l for l in first.lines if l.startswith("item ")][before:]
    check(new_items[0] == "item shader plasma", f"unexpected item line after SIGUSR1: {new_items[0]!r}")
    print("ok: SIGUSR1 starts the next item")

    # SIGTERM -> clean exit, socket gone
    first.proc.send_signal(signal.SIGTERM)
    code = first.wait_exit(5)
    check(code == 0, f"SIGTERM exit code {code!r}\n{first.diagnostics()}")
    check(not os.path.exists(sock_path), "socket file left behind after SIGTERM")
    client.close()
    print("ok: SIGTERM exits 0 and removes the socket")

    # out-of-range size -> exit 2 + fatal args
    bad = Saverd(binary, ["--only", shader, "--size", "3840x2160", "--socket",
                          os.path.join(tmp, "bad.sock"), "--audio", "synthetic"], tmp, "bad")
    code = bad.wait_exit(5)
    check(code == 2, f"--size 3840x2160 exit code {code!r} (want 2)")
    line = bad.wait_for_line(lambda l: l.startswith("fatal "), 2)
    check(line is not None and line.startswith("fatal args"), f"expected 'fatal args', got {line!r}")
    check(not os.path.exists(os.path.join(tmp, "bad.sock")), "bad-args run created a socket")
    print("ok: --size 3840x2160 exits 2 with fatal args")

    run_capture_gating(binary, shader, tmp)


def pw_node_count():
    """Number of 'noctalia-saverd' PipeWire nodes, or None when PipeWire is unusable."""
    try:
        out = subprocess.run(["pw-cli", "ls", "Node"], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if out.returncode != 0:
        return None
    return out.stdout.count('node.name = "noctalia-saverd"')


def wait_node_count(expected, timeout):
    deadline = time.monotonic() + timeout
    while True:
        n = pw_node_count()
        if n == expected:
            return True
        if time.monotonic() >= deadline:
            return False
        time.sleep(0.1)


def stays_node_count(expected, duration):
    """True if the node count equals `expected` on every sample for `duration` seconds."""
    deadline = time.monotonic() + duration
    while True:
        if pw_node_count() != expected:
            return False
        if time.monotonic() >= deadline:
            return True
        time.sleep(0.1)


def run_capture_gating(binary, shader, tmp):
    """The PipeWire node exists only while a client is connected AND requesting."""
    baseline = pw_node_count()
    if baseline is None:
        print("skip: pw-cli unavailable, capture gating not checked")
        return
    sock_path = os.path.join(tmp, "audio.sock")
    daemon = Saverd(binary, ["--only", shader, "--size", f"{WIDTH}x{HEIGHT}", "--socket", sock_path,
                             "--audio", "system"], tmp, "audio")
    ready = daemon.wait_for_line(lambda l: l.startswith(("ready ", "fatal ")), 10)
    check(ready == f"ready {WIDTH}x{HEIGHT}", f"audio run: got {ready!r}\n{daemon.diagnostics()}")
    if daemon.wait_for_line(lambda l: l.startswith("warn pipewire-unavailable"), 0.5):
        print("skip: PipeWire unavailable to saverd, capture gating not checked")
        return

    check(stays_node_count(baseline, 0.5), "PipeWire node exists with no client connected")
    client = Client(sock_path)
    check(stays_node_count(baseline, 1.0), "PipeWire node exists after HELLO but before any REQUEST")

    client.request()
    client.next_frame()
    check(wait_node_count(baseline + 1, 3), "PipeWire node did not appear after the first REQUEST")
    print("ok: capture starts with the first REQUEST")

    # Streaming keeps it alive for longer than the idle timeout.
    end = time.monotonic() + 3
    while time.monotonic() < end:
        client.request()
        client.next_frame()
    check(pw_node_count() == baseline + 1, "PipeWire node vanished while REQUESTs were flowing")

    # Screen off: still connected, no REQUESTs -> the node goes away within ~2 s + teardown.
    check(wait_node_count(baseline, 4),
          f"PipeWire node still present 4 s after the last REQUEST\n{daemon.diagnostics()}")
    check(daemon.proc.poll() is None, "saverd exited while idle")
    print("ok: capture stops while connected but idle")

    # Screen on again: the next REQUEST restarts it.
    client.request()
    client.next_frame()
    check(wait_node_count(baseline + 1, 3), "PipeWire node did not return after a new REQUEST")
    print("ok: capture restarts on the next REQUEST")

    client.close()
    check(wait_node_count(baseline, 3), "PipeWire node still present after the client disconnected")
    print("ok: capture stops when the client disconnects")

    daemon.proc.send_signal(signal.SIGTERM)
    check(daemon.wait_exit(5) == 0, f"audio run SIGTERM exit\n{daemon.diagnostics()}")


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    binary, shader = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])

    tmp = tempfile.mkdtemp(prefix="saverd-it-")
    signal.signal(signal.SIGALRM, on_alarm)
    signal.alarm(OVERALL_TIMEOUT_S)
    status = 1
    try:
        run(binary, shader, tmp)
        print("PASS")
        status = 0
    except Failure as e:
        print(f"FAIL: {e}", file=sys.stderr)
    except (OSError, socket.timeout) as e:
        print(f"FAIL: {type(e).__name__}: {e}", file=sys.stderr)
    finally:
        signal.alarm(0)
        kill_children()
        shutil.rmtree(tmp, ignore_errors=True)
    return status


if __name__ == "__main__":
    sys.exit(main())
