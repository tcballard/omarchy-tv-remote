"""Private Unix socket peers for testing lock state, panels and Wayland focus."""
from hashlib import md5
import os
from pathlib import Path
import struct
import socket
import threading
import time

RUNTIME = '/proc/self/cwd/runtime'
HASH = md5(b'/usr/share/omarchy/shell\nwayland-0', usedforsecurity=False).hexdigest()[:16]
LEGACY = 'omarchy-shell-'+HASH+'.sock'
MODERN = 'omarchy-shell-display-wayland-0.sock'
COMMANDS = {('lock','isLocked'):'false', ('shell','makaseOpen'):'no'}
REPLIES = {('\x1f'.join(k)+'\x1e').encode(): ('OK\x1f'+v+'\x1e').encode() for k,v in COMMANDS.items()}


def word(*nums):
    return struct.pack('='+'I'*len(nums), *nums)


def packet(obj, op, data):
    return word(obj, ((8 + len(data)) << 16) | op) + data


def string(text):
    data = text.encode() + b'\0'
    return word(len(data)) + data.ljust((len(data)+3)&~3, b'\0')


def exact(conn, count):
    data = bytearray()
    while len(data) < count:
        part = conn.recv(count - len(data))
        if not part:
            raise EOFError
        data.extend(part)
    return bytes(data)


def request(conn, obj, op):
    owner, tag = struct.unpack('=II', exact(conn, 8))
    size = tag >> 16
    if owner != obj or tag & 65535 != op or not 8 <= size <= 512:
        raise ValueError('unexpected fixture Wayland request')
    return exact(conn, size-8)


class Fixture:
    def __init__(self, names):
        self.names = names
        self.focus = 'streamhub'
        self.stop = threading.Event()
        self.errors = []
        self.threads = []
        self.reads = 0

    def shell(self, conn):
        data = bytearray()
        while b'\x1e' not in data and len(data) <= 64:
            part = conn.recv(64)
            if not part:
                raise EOFError
            data.extend(part)
        conn.sendall(REPLIES[bytes(data)])
        self.reads += 1

    def wayland(self, conn):
        interface = string('zwlr_foreign_toplevel_manager_v1')
        if request(conn,1,1) != word(2) or request(conn,1,0) != word(3):
            raise ValueError('unexpected registry query')
        conn.sendall(packet(2,0,word(7)+interface+word(3)) + packet(3,0,word(0)))
        if request(conn,2,0) != word(7)+interface+word(1,4) or request(conn,1,0) != word(5):
            raise ValueError('unexpected foreign toplevel query')
        obj = 0xff000000
        conn.sendall(packet(4,0,word(obj)) + packet(obj,0,string('Fixture')) +
                     packet(obj,1,string(self.focus)) + packet(obj,4,word(8,1,2)) +
                     packet(obj,5,b'') + packet(5,0,word(0)))

    def listen(self, listener, handle):
        with listener:
            try:
                while not self.stop.is_set():
                    try:
                        conn, _ = listener.accept()
                    except TimeoutError:
                        continue
                    with conn:
                        conn.settimeout(1)
                        handle(conn)
            except Exception as err:
                self.errors.append(err)

    def __enter__(self):
        for name in ['wayland-0', *self.names]:
            listener = socket.socket(socket.AF_UNIX)
            listener.bind(RUNTIME+'/'+name)
            listener.listen(8)
            listener.settimeout(.15)
            handle = self.wayland if name == 'wayland-0' else self.shell
            th = threading.Thread(target=self.listen, args=(listener, handle), daemon=True)
            th.start()
            self.threads.append(th)
        return self

    def __exit__(self, *exc):
        self.stop.set()
        for th in self.threads:
            th.join(2)
        if self.errors:
            raise self.errors[0]
