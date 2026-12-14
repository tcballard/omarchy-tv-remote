#!/usr/bin/python3 -IB
"""Validate the production payload without reading any pairing or touching input."""
import hashlib
import json
import os
from pathlib import Path
import runpy
import stat
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FILES = ('aarch64/receive', 'aarch64/tv-link', 'x86_64/tv-link')


def check(folder):
    actual = set()
    for path in folder.rglob('*'):
        assert not path.is_symlink()
        if not path.is_dir():
            actual.add(path.relative_to(folder).as_posix())
    assert actual == {*FILES, 'SHA256SUMS'}
    manifest = ''
    for name in FILES:
        prog = folder/name
        mode = prog.lstat().st_mode
        assert stat.S_ISREG(mode) and (mode & 0o100) and not mode & 0o7022
        data = prog.read_bytes()
        assert data.startswith(b'\x7fELF\x02\x01\x01') and data[16:18] == b'\x03\x00'
        assert data[18:20] == (b'\xb7\0' if name.startswith('aarch64/') else b'\x3e\0')
        for token in (b'--test-transport', b'--probe', b'python', b'/home/', b'/tmp/', b'.cache/orchard', b'-----BEGIN'):
            assert token not in data, (name, token)
        if name.endswith('tv-link'):
            assert all(opt in data for opt in (b'/usr/bin/ssh', b'-oStrictHostKeyChecking=yes',
                       b'-oIdentitiesOnly=yes', b'-oIdentityAgent=none', b'-oClearAllForwardings=yes',
                       b'tv-remote-v2', b'omarchy-tv', b'ssh-ed25519'))
            assert all(token not in data for token in (b'libglib', b'libgio', b'/dev/uinput', b'bash -c'))
        else:
            pairing = runpy.run_path(str(ROOT/'bin/pair'))
            assert pairing['receiver'](prog) == data
            if folder.resolve() == (ROOT/'libexec').resolve():
                assert hashlib.sha256(data).hexdigest() == pairing['RECEIVER_DIGEST']
        manifest += hashlib.sha256(data).hexdigest() + '  ' + name + '\n'
    assert (folder/'SHA256SUMS').read_text() == manifest


def installed():
    version = json.loads((ROOT/'manifest.json').read_text())['version']
    assert 'function runtimeVersion(): string { return "' + version + '" }' in (ROOT/'Service.qml').read_text()
    with tempfile.TemporaryDirectory() as tmp:
        for option, expected in (('--ui-v2', b'UNPAIRED\n'), ('--test-transport', b'ERROR\n')):
            p = sp.run([ROOT/'bin/tv-link',option], env={'HOME':tmp,'PATH':'/usr/bin'},
                       stdin=sp.DEVNULL, capture_output=True, timeout=4)
            assert p.returncode == 1 and p.stdout == expected and not p.stderr
        assert not list(Path(tmp).iterdir()), 'a runtime launch must not create credentials'


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    check(Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/'libexec')
    if len(sys.argv) == 1:
        installed()
    print('PASS three stripped native programs, checksums, safe entry points')
