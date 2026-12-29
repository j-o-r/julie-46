"""Minimal mido stand-in over ALSA rawmidi, for fm1_install.py without python-rtmidi.

fm1_install.py and fm1ports.py need only port names, SysEx send/receive,
open_input(..., callback=), open_output, Message.bytes/data/type, and
iter_pending. ALSA rawmidi is exclusive, so one fd is shared per device.
"""
import ctypes
import fcntl
import os
import select
import struct
import subprocess
import threading
import time

# linux/sound/asound.h: _IOWR('W', 0x10, struct snd_rawmidi_params)
_RAWMIDI_PARAMS = 0xC0305710
_STREAM_OUTPUT, _STREAM_INPUT = 0, 1


def _set_buffer(fd, stream, size=65536):
    buf = ctypes.create_string_buffer(48)
    struct.pack_into("i", buf, 0, stream)
    struct.pack_into("NNI", buf, 8, size, 1, 0)
    try:
        fcntl.ioctl(fd, _RAWMIDI_PARAMS, buf)
    except OSError:
        pass


def _amidi_ports():
    names = []
    try:
        out = subprocess.check_output(["amidi", "-l"], text=True, timeout=2)
    except Exception:
        return names
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0] in ("IO", "I", "O"):
            names.append(" ".join(parts[2:]))
    return names


def _ports():
    names = _amidi_ports()
    if names:
        return names
    found = []
    snd = "/dev/snd"
    if os.path.isdir(snd):
        for name in sorted(os.listdir(snd)):
            if name.startswith("midiC"):
                found.append(name)
    return found


def _dev_for(name):
    try:
        out = subprocess.check_output(["amidi", "-l"], text=True, timeout=2)
        for line in out.splitlines():
            parts = line.split()
            if len(parts) >= 3 and " ".join(parts[2:]) == name:
                hw = parts[1]
                _, card, dev, _sub = hw.replace(",", ":").split(":")
                return f"/dev/snd/midiC{card}D{dev}"
    except Exception:
        pass
    path = f"/dev/snd/{name}"
    if os.path.exists(path):
        return path
    raise OSError(f"no rawmidi for {name!r}")


class Message:
    def __init__(self, type, data=None, **kwargs):
        self.type = type
        self.data = list(data or [])
        for k, v in kwargs.items():
            setattr(self, k, v)

    def bytes(self):
        if self.type == "sysex":
            return bytes([0xF0, *self.data, 0xF7])
        raise ValueError(self.type)


class _Hub:
    def __init__(self, path):
        self.path = path
        self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
        _set_buffer(self.fd, _STREAM_OUTPUT)
        _set_buffer(self.fd, _STREAM_INPUT)
        self.refs = 0
        self.buf = bytearray()
        self.lock = threading.Lock()
        self.subs = []

    def parse(self, chunk):
        self.buf.extend(chunk)
        msgs = []
        i = 0
        b = self.buf
        while i < len(b):
            if b[i] == 0xF0:
                j = i + 1
                while j < len(b) and b[j] != 0xF7:
                    j += 1
                if j >= len(b):
                    break
                msgs.append(Message("sysex", data=list(b[i + 1:j])))
                i = j + 1
            else:
                i += 1
        del b[:i]
        return msgs

    def pump(self):
        chunks = []
        while True:
            try:
                data = os.read(self.fd, 8192)
            except BlockingIOError:
                break
            except OSError:
                break
            if not data:
                break
            chunks.append(data)
        if not chunks:
            return []
        return self.parse(b"".join(chunks))

    def write_all(self, data):
        view = memoryview(data)
        deadline = time.monotonic() + 5.0
        while view:
            try:
                n = os.write(self.fd, view)
                view = view[n:]
            except BlockingIOError:
                if time.monotonic() > deadline:
                    raise
                select.select([], [self.fd], [], 0.2)
            except InterruptedError:
                continue


_hubs = {}
_hubs_lock = threading.Lock()


def _hub(name):
    path = _dev_for(name)
    with _hubs_lock:
        h = _hubs.get(path)
        if h is None:
            h = _Hub(path)
            _hubs[path] = h
        h.refs += 1
        return h


def _drop(h):
    with _hubs_lock:
        h.refs -= 1
        if h.refs <= 0:
            try:
                os.close(h.fd)
            except OSError:
                pass
            _hubs.pop(h.path, None)


class _Port:
    def __init__(self, name, callback=None):
        self.name = name
        self.hub = _hub(name)
        self._closed = False
        self._pending = []
        self._cb = callback
        self._thr = None
        if callback:
            self.hub.subs.append(callback)
            self._thr = threading.Thread(target=self._loop, daemon=True)
            self._thr.start()

    def _loop(self):
        while not self._closed:
            r, _, _ = select.select([self.hub.fd], [], [], 0.05)
            if not r:
                continue
            with self.hub.lock:
                msgs = self.hub.pump()
            for m in msgs:
                for cb in list(self.hub.subs):
                    cb(m)

    def iter_pending(self):
        with self.hub.lock:
            got = self.hub.pump()
            pending, self._pending = self._pending, []
            return pending + got

    def close(self):
        if self._closed:
            return
        self._closed = True
        if self._cb and self._cb in self.hub.subs:
            self.hub.subs.remove(self._cb)
        if self._thr:
            self._thr.join(timeout=1)
        _drop(self.hub)

    def send(self, msg):
        self.hub.write_all(msg.bytes())


def get_input_names():
    return _ports()


def get_output_names():
    return _ports()


def open_input(name, callback=None):
    return _Port(name, callback=callback)


def open_output(name):
    return _Port(name)
