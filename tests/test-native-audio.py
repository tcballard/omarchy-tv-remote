#!/usr/bin/env python3
"""Exercise a compiled tests/native-audio.cpp in a disposable audio session."""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import select
import socket
import subprocess as sp
import tempfile
import time


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(3)
        except sp.TimeoutExpired:
            process.kill()
            process.wait(3)


def until(check, name):
    end = time.monotonic() + 7
    while time.monotonic() < end:
        if check():
            return
        time.sleep(.05)
    raise RuntimeError("Timed out waiting for " + name)


def check(root, cleanup, binary, no_service):
    # Do not inherit a display, desktop bus, credentials, socket or sound
    # profile. WirePlumber's policy-only profile has no device monitors.
    for name in ("config", "cache", "data", "state", "pulse"):
        (root/name).mkdir(mode=0o700)
    (root/"client.conf").write_text("autospawn = no\n")
    (root/"no-pcm").touch()
    address = root/"pulse/native"
    env = dict(PATH="/usr/bin:/bin", LC_ALL="C.UTF-8", HOME=str(root), TMPDIR=str(root),
               XDG_RUNTIME_DIR=str(root), XDG_CONFIG_HOME=str(root/"config"),
               XDG_DATA_HOME=str(root/"data"), XDG_STATE_HOME=str(root/"state"),
               XDG_CACHE_HOME=str(root/"cache"), ALSA_CONFIG_PATH=str(root/"no-pcm"),
               DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(root/"bus"),
               DBUS_SYSTEM_BUS_ADDRESS="unix:path=" + str(root/"no-system"),
               PIPEWIRE_RUNTIME_DIR=str(root), PIPEWIRE_REMOTE="pipewire-0",
               PULSE_CLIENTCONFIG=str(root/"client.conf"), PULSE_SERVER="unix:" + str(address))

    def spawn(*args, driver=False):
        child = sp.Popen(args, cwd=root, env=env, text=True, stderr=sp.DEVNULL,
                         stdin=sp.PIPE if driver else sp.DEVNULL,
                         stdout=sp.PIPE if driver else sp.DEVNULL)
        cleanup.callback(stop, child)
        return child

    worker = spawn(binary, driver=True)

    def probe(expected, count=1):
        worker.stdin.write(f"{count}\n")
        worker.stdin.flush()
        assert select.select([worker.stdout], [], [], 2 + count * .15)[0], "blocked audio probe"
        reply = worker.stdout.readline().split()
        assert len(reply) == 4 and reply[0] == expected, (expected, reply)
        median, maximum, cpu = map(int, reply[1:])
        assert maximum < 500_000, "audio probe exceeded its deadline"
        if count > 1:
            print(f"PASS {count} {expected} probes, median {median} us, max {maximum} us, CPU {cpu} us/call")
        return median, cpu

    def usage():
        proc = Path(f"/proc/{worker.pid}")
        return tuple(len(list((proc/name).iterdir())) for name in ("fd", "task"))

    probe("None")
    baseline = usage()
    probe("None", 256)
    assert usage() == baseline and not address.exists()
    if no_service:
        return

    # A socket that accepts connections but never replies must not stall
    # the status worker or busy-loop during its handshake.
    with socket.socket(socket.AF_UNIX) as stalled:
        stalled.bind(str(address))
        stalled.listen(1)
        wall, cpu = probe("None")
        assert 80_000 <= wall and cpu < wall // 2, (wall, cpu)
        print(f"PASS stalled service returned None after {wall} us, CPU {cpu} us")
    address.unlink()
    assert usage() == baseline

    def pactl(*args):
        # Test setup only. Address the private Pulse server explicitly.
        result = sp.run(["pactl", "--server=" + env["PULSE_SERVER"], *args], env=env, cwd=root,
                        stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.DEVNULL, text=True, timeout=2)
        return result.stdout.strip() if result.returncode == 0 else None

    def start_pulse():
        pulse = spawn("pipewire-pulse")
        until(lambda: address.is_socket() and pactl("get-default-sink") == "auto_null", "private dummy sink")
        probe("None")
        return pulse

    def add_sink(name):
        module = pactl("load-module", "module-null-sink", "sink_name=" + name)
        assert module and module.isdecimal()
        until(lambda: pactl("set-sink-mute", name, "0") is not None, "new test sink")
        assert pactl("set-default-sink", name) is not None
        until(lambda: pactl("get-default-sink") == name, "default sink selection")
        probe("Sound")

    spawn("dbus-daemon", "--session", "--nofork", "--address=" + env["DBUS_SESSION_BUS_ADDRESS"])
    until(lambda: (root/"bus").is_socket(), "private session bus")
    spawn("pipewire")
    until(lambda: (root/"pipewire-0").is_socket(), "private PipeWire")
    spawn("wireplumber", "--profile", "policy")
    pulse = start_pulse()
    add_sink("RemoteFixtureA")
    assert pactl("set-sink-mute", "RemoteFixtureA", "1") is not None
    probe("Muted")
    add_sink("RemoteFixtureB")
    probe("Sound", 64)
    assert pactl("set-default-sink", "RemoteFixtureA") is not None
    until(lambda: pactl("get-default-sink") == "RemoteFixtureA", "restored default sink")
    probe("Muted", 64)
    assert usage() == baseline, "descriptors or threads retained"
    stop(pulse)
    probe("None")
    start_pulse()
    add_sink("RemoteFixtureC")
    assert usage() == baseline
    print("PASS auto_null, mute, default sink changes, disconnect, reconnect, descriptor and thread counts")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--no-service", action="store_true", help="only check the missing-server case")
    if not __debug__:
        parser.error("Python assertions must be enabled")
    args = parser.parse_args()
    os.umask(0o077)
    with tempfile.TemporaryDirectory(prefix="a-") as folder, ExitStack() as cleanup:
        check(Path(folder), cleanup, args.binary.resolve(strict=True), args.no_service)
