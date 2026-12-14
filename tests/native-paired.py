#!/usr/bin/env python3
"""Run the native receiver with the unified controller, using pipes only."""
import argparse
import os
from pathlib import Path
import runpy
import select
import shutil
import struct
import subprocess as sp
import tempfile
import time


# Check the negotiated protocol, never execute a remote command. The receiver
# harness takes an open FIFO descriptor in place of a Linux input device.
TRANSPORT = r'''#!/usr/bin/python3 -IB
import os, sys
from pathlib import Path
assert sys.argv[-2:] == ["tablet@192.168.25.8", "tv-remote-v2"]
os.environ["SSH_ORIGINAL_COMMAND"] = sys.argv[-1]
with Path("launches").open("a") as out:
    print(os.getpid(), file=out)
with open("gate", "rb", buffering=0) as gate:
    assert gate.read(1) == b"+"
events = os.open("events", os.O_WRONLY)
os.set_inheritable(events, True)
session = os.environ["NATIVE_SESSION"]
os.execv(session, [session, str(events)])
'''

EVENT = struct.Struct("@llHHi")  # Linux input_event on the test host
STALE = b"Text 012345abcdef 1 stale\n"


def tap(code):
    sync = EVENT.pack(0, 0, 0, 0, 0)
    return EVENT.pack(0, 0, 1, code, 1) + sync + EVENT.pack(0, 0, 1, code, 0) + sync


def expect(fd, data, phase):
    end = time.monotonic() + 4
    while data:
        if not select.select([fd], [], [], max(0, end - time.monotonic()))[0]:
            raise AssertionError(f"{phase}: timed out with {len(data)} bytes outstanding")
        chunk = os.read(fd, len(data))
        assert chunk and data.startswith(chunk), f"{phase}: unexpected response or EOF"
        data = data[len(chunk):]


def exchange(proc, events, commands, codes):
    # A rejected, expired edit grant is a response barrier. All prior key
    # reports must have reached the FIFO before the rejection is emitted.
    proc.stdin.write(commands + STALE)
    expect(events, b"".join(map(tap, codes)), "press/release")
    expect(proc.stdout.fileno(), b"Rejected\n", "expired grant")
    assert not select.select([events], [], [], 0)[0], "extra input after expected key reports"


def connect(home, env, attempt):
    gate = os.open(home/"gate", os.O_RDWR | os.O_NONBLOCK)
    events = os.open(home/"events", os.O_RDONLY | os.O_NONBLOCK)
    proc = sp.Popen([home/"bin/tv-link", "--ui-v2"], cwd=home, env=env,
                    stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE, bufsize=0)
    try:
        # Queue both a full and a split frame *before* allowing Ready v2.
        check_split = attempt == 1
        if check_split:
            proc.stdin.write(b"Select\nSe")
        os.write(gate, b"+")
        expect(proc.stdout.fileno(), b"READY\nSTATE Home None\n", "handshake")
        exchange(proc, events, b"lect\nRight\n" if check_split else b"Right\n", [106])
        if attempt == 1:
            exchange(proc, events, b"Left\nDown\nRight\nUp\n" * 32, [105, 108, 106, 103] * 32)
            exchange(proc, events, b"Rewind\nCaptions\nBrowserForward\nRotate\nGuide\nQueue\n", [])
            exchange(proc, events, b"Select\nBack\nHome\n", [28, 1, 183])
            # Breaking the FIFO makes the receiver's next write fail. Keep
            # UI stdin open until the bridge itself reports loss and exits.
            os.close(events)
            events = -1
            proc.stdin.write(b"Select\nSe")
            expect(proc.stdout.fileno(), b"OFFLINE\n", "disconnect")
            assert proc.wait(timeout=4) == 1
        elif attempt == 2:
            # Unlike a valid command unsupported at Home, an unknown frame
            # must end the session without issuing any key event.
            proc.stdin.write(b"UnknownAction\n")
            expect(proc.stdout.fileno(), b"ERROR\n", "invalid action")
            assert proc.wait(timeout=4) == 1
        else:
            # Reopen the same pairing. Nothing may be replayed, including
            # unfinished input when an otherwise healthy UI closes.
            exchange(proc, events, b"Down\n", [108])
            proc.stdin.write(b"Sele")
        assert proc.communicate(timeout=4) == (b"", b"")
        assert proc.returncode == (0 if attempt == 3 else 1)
        pids = (home/"launches").read_text().splitlines()
        assert len(pids) == attempt, "unexpected transport retry"
        assert not Path("/proc", pids[-1]).exists(), "receiver process survived session"
        if events >= 0:
            assert os.read(events, 1) == b"", "late key report or surviving writer"
    finally:
        os.close(gate)
        if events >= 0:
            os.close(events)
        if proc.poll() is None:
            proc.terminate()
            proc.communicate(timeout=4)


def exercise(bridge, session):
    # native-session rejects HOME and XDG_RUNTIME_DIR outside /tmp.
    with tempfile.TemporaryDirectory(dir="/tmp", prefix="tv-paired-") as tmp:
        home = Path(tmp)
        runtime = home/"runtime"
        runtime.mkdir()
        (home/"bin").mkdir()
        local = home/"bin/tv-link"
        shutil.copy(bridge, local)
        config = home/".config/omarchy-tv-remote"
        config.mkdir(parents=True)
        (config/"host").write_text("192.168.25.8\n")
        (config/"known_hosts").write_text("omarchy-tv ssh-ed25519 fake\n")
        (config/"id_ed25519").write_text("synthetic")
        (home/"ssh").write_text(TRANSPORT)
        (home/"ssh").chmod(0o700)
        for name in ("gate", "events"):
            os.mkfifo(home/name, 0o600)
        missing = "unix:path=" + str(runtime/"missing-bus")
        env = dict(HOME=tmp, PATH=tmp, TMPDIR=tmp, XDG_RUNTIME_DIR=str(runtime),
                   DBUS_SESSION_BUS_ADDRESS=missing, DBUS_SYSTEM_BUS_ADDRESS=missing,
                   PULSE_SERVER="unix:" + str(runtime/"missing-pulse"),
                   NATIVE_SESSION=str(session))
        for attempt in (1, 2, 3):
            connect(home, env, attempt)
        print("PASS pairing, 128 ordered moves, unsupported and invalid actions, disconnect and clean reopen passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("controller", type=Path)
    parser.add_argument("native_session", type=Path)
    args = parser.parse_args()
    if not __debug__:
        parser.error("assertions must be enabled")
    os.umask(0o077)
    session = args.native_session.resolve(strict=True)
    if session.name != "native-session" or b"/dev/uinput" in session.read_bytes():
        parser.error("expected tests/native-session.cpp harness")
    validate = runpy.run_path(str(Path(__file__).with_name("native-client.py")))["validate_build"]
    link = args.controller.resolve(strict=True)
    validate(link)
    exercise(link, session)
