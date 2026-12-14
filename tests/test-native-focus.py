#!/usr/bin/python3 -IB
"""Exercise native foreground and PIN checks. --sockets adds private AF_UNIX peers."""
import argparse
from contextlib import chdir
import json
import os
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
WRAPPED = ('lstat', 'socket', 'connect', 'getsockopt', 'send', 'recv', 'poll')


def real_sockets(exe, env):
    # Import just the synthetic listeners. Never install a wrapper or launch
    # omarchy-shell, Quickshell, a compositor or the real receiver.
    fixture = runpy.run_path(str(ROOT / 'tests/shell-fixture.py'))
    replies = fixture['REPLIES']
    initial = replies.copy()
    env.update(XDG_RUNTIME_DIR=fixture['RUNTIME'], WAYLAND_DISPLAY='wayland-0',
               OMARCHY_PATH='/usr/share/omarchy')

    def verify(kind, expected):
        subprocess.run([exe, kind, expected], env=env, check=True, timeout=3)

    for name in (fixture['MODERN'], fixture['LEGACY']):
        replies.update(initial)
        folder = Path(name + '.test')
        folder.mkdir()
        with chdir(folder):
            Path('runtime').mkdir(mode=0o700)
            with fixture['Fixture']([name]) as server:
                verify('app', 'streamhub')
                server.focus = 'Org.Omarchy.Streamhub-IPLAYER'
                verify('app', 'org.omarchy.streamhub-iplayer')
                panel = b'shell\x1fmakaseOpen\x1e'
                replies[panel] = b'OK\x1fyes\x1e'
                verify('app', 'org.omarchy.makase')
                replies[panel] = b'SKIP\x1e'
                verify('app', 'org.omarchy.streamhub-iplayer')
                replies[b'lock\x1fisLocked\x1e'] = b'OK\x1ftrue\x1e'
                verify('app', '')
                for screens in (1, 2):
                    status = dict(locked=True, secure=True, sessionLocked=True,
                                  authenticating=False, realScreens=screens)
                    replies[b'lock\x1fstatus\x1e'] = b'OK\x1f'+json.dumps(status).encode()+b'\x1e'
                    verify('pin', 'yes' if screens == 1 else 'no')
            if server.reads != 11:
                raise RuntimeError('unexpected shell read count')
    print('PASS native focus with private modern and legacy shell and Wayland sockets')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sockets', action='store_true')
    args = parser.parse_args()
    os.umask(0o077)
    with tempfile.TemporaryDirectory() as tmp, chdir(tmp):
        env = dict(HOME=tmp, TMPDIR=tmp, PATH='/usr/bin:/bin', LC_ALL='C')
        flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'json-c'],
                                        env=env, text=True, timeout=5)
        compile_cmd = ['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                       '-I', ROOT / 'native', ROOT / 'native/focus.cpp',
                       ROOT / 'tests/native-focus.cpp', *shlex.split(flags)]
        wrap = ['-Wl,--wrap='+name for name in WRAPPED]
        subprocess.run([*compile_cmd, '-DTVREMOTE_MOCK_IO', *wrap, '-o', 'mock'],
                       check=True, env=env, timeout=30)
        subprocess.run(['./mock'], check=True, env=env, timeout=5)
        if args.sockets:
            subprocess.run([*compile_cmd, '-o', 'probe'], check=True, env=env, timeout=30)
            real_sockets(Path('probe').resolve(), env)


if __name__ == '__main__':
    main()
