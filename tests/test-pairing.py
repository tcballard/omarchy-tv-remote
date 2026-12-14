#!/usr/bin/python3 -IB
"""Local setup tests. No real identities, SSH processes or device accesses."""
import base64
from contextlib import redirect_stdout
import hashlib
import io
import os
from pathlib import Path
import runpy
import stat
import struct
import subprocess
from types import SimpleNamespace
import tempfile
import unittest
from unittest.mock import patch

main = runpy.run_path(str(Path(__file__).resolve().parents[1]/'bin/pair'))['main']
api = main.__globals__
desktop_home = api['desktop']
packaged_receiver = api['RECEIVER']
ADDRESS = '10.23.45.6'
OTHER = '172.23.45.6'


def public(index):
    return b'ssh-ed25519 ' + base64.b64encode(api['PREFIX'] + bytes([index])*32)


def fixture_elf():
    # Header and two segments only. This file cannot be executed.
    data = bytearray(4096)
    data[:7] = b'\x7fELF\x02\x01\x01'
    struct.pack_into('<HHIQQ', data, 16, 3, 183, 1, 512, 64)
    struct.pack_into('<HHH', data, 52, 64, 56, 2)
    loader = b'/lib/ld-linux-aarch64.so.1\0'
    struct.pack_into('<IIQQQQQQ', data, 64, 3, 4, 256, 256, 0, len(loader), len(loader), 1)
    struct.pack_into('<IIQQQQQQ', data, 120, 1, 5, 0, 0, 0, 4096, 4096, 4096)
    data[256:256+len(loader)] = loader
    return bytes(data) + b'apple,j42d /dev/uinput tv-remote-v2 org.omarchy.StreamHub.Web'


def write(path, data, mode=0o600):
    path.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
    path.write_bytes(data)
    path.chmod(mode)
    return path


class Pair(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.home = self.root/'desktop'
        self.home.mkdir(mode=0o700)
        self.config = self.home/'.config/omarchy-tv-remote'
        self.receiver = self.config/'receive'
        self.auth = self.home/'.ssh/authorized_keys'
        self.tv = write(self.root/'tv.pub', public(3) + b' TV host comment\n')
        self.one, self.two = (write(self.root/f'controller{i}.pub', public(i)+b' comment\n') for i in (1,2))
        self.build = write(self.root/'arm', fixture_elf())
        self.roles = []
        self.keys = 0

        def desktop(tv):
            self.roles.append(tv)
            return self.home, self.home.stat().st_dev

        def fake_keygen(args, **opts):
            self.assertEqual(args[0], '/usr/bin/ssh-keygen')
            self.assertEqual(opts['stdin'], subprocess.DEVNULL)
            self.assertEqual(opts['stderr'], subprocess.DEVNULL)
            path = Path(args[-1])
            self.assertTrue(path.is_relative_to(self.config))
            if '-y' in args:
                return subprocess.CompletedProcess(args, 0, stdout=public(1)+b' ignored\n')
            self.assertIn('ed25519', args)
            self.assertFalse(path.exists())
            self.keys += 1
            write(path, b'synthetic identity')
            write(path.with_suffix('.pub'), public(1))
            return subprocess.CompletedProcess(args, 0, stdout=b'')

        for stub in (patch.dict(api, desktop=desktop, TV_KEY=self.tv, RECEIVER=self.build),
                     patch.object(subprocess, 'run', side_effect=fake_keygen)):
            stub.start()
            self.addCleanup(stub.stop)

    def invoke(self, *args):
        output = io.StringIO()
        with redirect_stdout(output):
            main(list(map(str, args)))
        if args[0] != '--help':
            self.assertEqual(self.roles[-1], args[0] not in ('init', 'pin', 'pin-stdin'))
        return output.getvalue()

    def deny(self, *args):
        with self.assertRaises((ValueError, OSError)):
            self.invoke(*args)

    def test_help_is_local(self):
        for item in ([], ['pin'], ['allow'], ['list'], ['tv-key'], ['init'], ['revoke'], ['invite'], ['pin-stdin'], ['receiver-update']):
            with self.assertRaises(SystemExit) as status:
                self.invoke(*item, '--help')
            self.assertEqual(status.exception.code, 0)
        self.assertEqual(self.roles, [])
        self.assertEqual(packaged_receiver, Path(__file__).resolve().parents[1]/'libexec/aarch64/receive')

    def pipe(self, line, *args):
        with patch.object(api['sys'], 'stdin', SimpleNamespace(buffer=io.BytesIO(line), isatty=lambda: False)):
            return self.invoke(*args)

    def test_reply_over_private_pipe(self):
        request = self.invoke('init').encode()
        with patch.object(api['pwd'], 'getpwuid', return_value=SimpleNamespace(pw_name='viewer')):
            reply = self.pipe(request, 'allow', '-', '--address', ADDRESS)
            self.assertEqual(reply, self.invoke('invite', ADDRESS))
        self.assertEqual(reply.encode(), b'omarchy-tv-v1 viewer@' + ADDRESS.encode() + b' ' + public(3) + b'\n')
        self.assertEqual(self.pipe(reply.encode(), 'pin-stdin'), '')
        self.assertEqual((self.config/'user').read_bytes(), b'viewer\n')
        self.assertEqual((self.config/'host').read_text(), ADDRESS + '\n')
        self.assertEqual((self.config/'known_hosts').read_bytes(), b'omarchy-tv ' + public(3) + b'\n')
        self.assertEqual(self.keys, 1)

    def test_no_request_no_trust(self):
        valid = api['invitation'](ADDRESS, 'viewer', public(3)).encode()
        with self.assertRaises((OSError, ValueError)):
            self.pipe(valid, 'pin-stdin')
        self.assertFalse(self.config.exists())
        self.assertEqual(self.keys, 0)
        self.deny('allow', self.tv)
        self.deny('allow', self.one, '--address', '127.0.0.1')
        self.assertFalse(self.auth.exists())

    def test_reject_untrusted_replies_before_network(self):
        self.invoke('init')
        valid = api['invitation'](ADDRESS, 'viewer', public(3)).encode()
        for bad in (valid.replace(b'viewer', b'root'), valid.replace(b'viewer', b'-o'),
                    valid.replace(ADDRESS.encode(), b'127.0.0.1'), valid + b' command',
                    valid.replace(b'v1', b'v2'), valid.replace(public(3), public(1)),
                    b'x'*2000, b'\0', b'', valid[:-1], public(2)):
            with self.assertRaises(ValueError):
                self.pipe(bad+b'\n', 'pin-stdin')
            self.assertFalse((self.config/'known_hosts').exists())
        self.pipe(valid + b'\r\n', 'pin-stdin')
        with self.assertRaises(ValueError):
            self.pipe(valid.replace(public(3), public(2)), 'pin-stdin')
        self.assertEqual((self.config/'known_hosts').read_bytes(), b'omarchy-tv ' + public(3) + b'\n')

    def test_controller_uses_active_home_and_saved_user(self):
        with patch.dict(os.environ, {'HOME': str(self.home), 'ORCHARD_HOST': 'ignored'}, clear=True), \
                patch.dict(api, desktop=desktop_home), \
                patch.object(api['pwd'], 'getpwuid', side_effect=AssertionError('unexpected account lookup')), \
                redirect_stdout(io.StringIO()):
            main(['init'])
            main(['pin', ADDRESS, str(self.tv), '--user', '_tv-2'])
            user = self.config/'user'
            self.assertEqual(user.read_bytes(), b'_tv-2\n')
            user.write_bytes(b'_tv-2')
            saved = user.stat()
            main(['pin', OTHER, str(self.tv)])
            self.assertTrue(os.path.samestat(saved, user.stat()))
            self.assertEqual(user.read_bytes(), b'_tv-2')
            self.assertEqual((self.config/'host').read_text(), OTHER + '\n')
            self.assertTrue((self.config/'id_ed25519').is_file())

    def test_identity_created_once_and_only_public_output(self):
        for _ in range(2):
            self.assertEqual(self.invoke('init'), public(1).decode() + '\n')
        self.assertEqual(self.keys, 1)
        self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o700)
        for name in ('id_ed25519', 'id_ed25519.pub'):
            self.assertEqual(stat.S_IMODE((self.config/name).stat().st_mode), 0o600)
        identity, pub = self.config/'id_ed25519', self.config/'id_ed25519.pub'
        pub.unlink()
        self.assertEqual(self.invoke('init'), public(1).decode() + '\n')
        pub.write_bytes(public(2))
        self.deny('init')
        self.assertEqual(identity.read_bytes(), b'synthetic identity')
        self.assertEqual(pub.read_bytes(), public(2))
        identity.unlink()
        self.deny('init')
        self.assertEqual(self.keys, 1)

    def test_identity_permissions_and_links(self):
        identity = write(self.config/'id_ed25519', b'fixture', 0o644)
        self.deny('init')
        identity.chmod(0o600)
        os.link(identity, self.root/'copy')
        self.deny('init')
        identity.unlink()
        identity.symlink_to(self.root/'copy')
        self.deny('init')
        self.assertEqual(self.keys, 0)

    def test_trusted_pin_preserves_key_and_explicit_user(self):
        self.assertEqual(self.invoke('tv-key'), public(3).decode() + '\n')
        self.assertFalse(self.config.exists())
        self.invoke('pin', ADDRESS, self.tv, '--user', 'living_room-2')
        pin = self.config/'known_hosts'
        user, host = self.config/'user', self.config/'host'
        old = pin.stat()
        self.assertEqual(pin.read_bytes(), b'omarchy-tv ' + public(3) + b'\n')
        for ip in (OTHER, '192.168.222.12', ADDRESS):
            self.invoke('pin', ip, self.tv)
            self.assertEqual(user.read_bytes(), b'living_room-2\n')
            self.assertEqual(host.read_text(), ip + '\n')
            self.assertTrue(os.path.samestat(old, pin.stat()))
        self.deny('pin', OTHER, self.one, '--user', 'other')
        self.assertEqual(user.read_bytes(), b'living_room-2\n')
        self.assertEqual(host.read_text(), ADDRESS + '\n')
        self.invoke('pin', OTHER, self.tv, '--user', 'other')
        self.assertEqual(user.read_bytes(), b'other\n')
        for item in (pin, user, host):
            self.assertEqual(stat.S_IMODE(item.stat().st_mode), 0o600)

    def test_legacy_pin_and_invalid_data(self):
        saved = b'omarchy-tv ' + public(3) + b' preserved comment\n'
        pin = write(self.config/'known_hosts', saved)
        write(self.config/'host', (ADDRESS + '\n').encode())
        self.invoke('pin', OTHER, self.tv)
        self.assertEqual((self.config/'user').read_bytes(), b'tablet\n')
        self.assertEqual(pin.read_bytes(), saved)
        for value in ('', 'root', '-bad', 'BAD', 'a.b', 'user@host', 'a\n', 'x'*33, '1name', 'é'):
            self.deny('pin', ADDRESS, self.tv, '--user=' + value)
        for value in ('127.0.0.1', '172.15.0.1', '172.32.0.1', 'example.org', '169.254.1.2',
                      '192.0.2.1', '::1', '10.0.0.4\n', '10.0.0.0/8'):
            self.deny('pin', value, self.tv)
        self.assertEqual((self.config/'host').read_text(), OTHER + '\n')
        pin.write_bytes(saved + b'# local changes\n')
        self.deny('pin', ADDRESS, self.tv)
        self.assertEqual(pin.read_bytes(), saved + b'# local changes\n')

    def test_partial_account_change_keeps_previous_pair(self):
        self.invoke('pin', ADDRESS, self.tv, '--user', 'first')
        original = api['put']
        for missing in (False, True):
            if missing:
                (self.config/'user').unlink()

            def fail_target(path, *args, **kw):
                if path.name == 'host':
                    self.assertFalse(path.exists())
                    self.assertEqual((self.config/'user').read_text(), 'second\n')
                    raise OSError('interrupted write')
                return original(path, *args, **kw)

            with patch.dict(api, put=fail_target):
                self.deny('pin', OTHER, self.tv, '--user', 'second')
            self.assertEqual((self.config/'host').read_text(), ADDRESS + '\n')
            if missing:
                self.assertFalse((self.config/'user').exists())
            else:
                self.assertEqual((self.config/'user').read_text(), 'first\n')

    def test_partial_new_pin_never_exposes_address(self):
        original = api['put']
        def fail_login(path, *args, **kw):
            if path.name == 'user':
                raise OSError('interrupted')
            return original(path, *args, **kw)
        with patch.dict(api, put=fail_login):
            self.deny('pin', ADDRESS, self.tv, '--user', 'explicit')
        self.assertFalse((self.config/'host').exists())
        self.deny('pin', OTHER, self.one)
        self.invoke('pin', OTHER, self.tv, '--user', 'explicit')
        self.assertEqual((self.config/'user').read_text(), 'explicit\n')


    def test_two_controllers_revoke_only_selected(self):
        unrelated = b'# another service\n# keep trailing spaces   '
        write(self.auth, unrelated)
        self.invoke('allow', self.one)
        original = self.auth.read_bytes()
        self.invoke('allow', self.one)
        self.assertEqual(self.auth.read_bytes(), original)
        self.invoke('allow', self.two, '--receiver', self.build)
        entries = self.auth.read_bytes()
        self.assertEqual(entries.count(b'restrict,command='), 2)
        self.assertEqual(entries.count(b'command="~/.config/omarchy-tv-remote/receive"'), 2)
        self.assertNotIn(b'comment', entries)
        self.assertEqual(self.receiver.read_bytes(), fixture_elf())
        self.assertEqual(stat.S_IMODE(self.receiver.stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE(self.auth.stat().st_mode), 0o600)
        labels = ['SHA256:' + base64.b64encode(hashlib.sha256(
            base64.b64decode(public(n).split()[1])).digest()).decode().rstrip('=') for n in (1,2)]
        self.assertEqual(self.invoke('list').splitlines(), sorted(labels))
        self.invoke('revoke', self.two)
        self.assertEqual(self.auth.read_bytes(), original)
        self.assertEqual(self.invoke('list').splitlines(), labels[:1])
        self.deny('revoke', self.two)
        self.invoke('revoke', self.one)
        self.assertEqual(self.auth.read_bytes(), unrelated)
        self.assertEqual(self.invoke('list'), '')
        self.assertEqual(self.receiver.read_bytes(), fixture_elf())

    def test_read_only_empty_listing_and_missing_revoke(self):
        self.assertEqual(self.invoke('list'), '')
        self.deny('revoke', self.one)
        self.assertEqual(list(self.home.iterdir()), [])

    def test_legacy_pair_is_recognized_but_never_silently_migrated(self):
        old = api['authorization'](public(1), legacy=True)
        write(self.auth, old)
        write(self.receiver, b'legacy script', 0o700)
        self.assertEqual(self.invoke('list').splitlines(), [api['fingerprint'](public(1))])
        for path in (self.one, self.two):
            self.deny('allow', path)
            self.assertEqual(self.auth.read_bytes(), old)
        self.invoke('revoke', self.one)
        self.assertEqual(self.auth.read_bytes(), b'')
        self.assertEqual(self.receiver.read_bytes(), b'legacy script')
        self.deny('allow', self.two)
        self.assertEqual(self.receiver.read_bytes(), b'legacy script')

    def test_previous_native_and_restricted_coexist(self):
        previous = api['authorization'](public(1), previous=True)
        write(self.auth, previous)
        write(self.receiver, fixture_elf(), 0o700)
        self.invoke('allow', self.one)
        self.invoke('allow', self.two)
        restricted = api['authorization'](public(2))
        self.assertEqual(self.auth.read_bytes(), restricted + previous)
        self.invoke('revoke', self.one)
        self.assertEqual(self.auth.read_bytes(), restricted)

    def test_reject_self_pin_from_file(self):
        self.invoke('init')
        self.deny('pin', ADDRESS, self.one)
        self.assertFalse((self.config/'known_hosts').exists())
        self.invoke('pin', ADDRESS, self.tv)

    def test_unmanaged_or_edited_keys_are_untouched(self):
        row = api['authorization'](public(1))
        for data in (public(1)+b' unrelated\n', row.replace(b'restrict,', b''),
                     row+public(1)+b' duplicate\n',
                     row+row, row.replace(api['TAG'], b''), row.replace(public(1), b'wrong')):
            write(self.auth, data)
            self.deny('allow', self.one)
            self.deny('revoke', self.one)
            self.assertEqual(self.auth.read_bytes(), data)
            self.assertFalse(self.receiver.exists())

    def test_native_update_keeps_pairings(self):
        self.assertEqual(hashlib.sha256(packaged_receiver.read_bytes()).hexdigest(), api['RECEIVER_DIGEST'])
        self.deny('receiver-update', '--apply')
        self.invoke('allow', self.one)
        self.invoke('allow', self.two)
        auth = self.auth.read_bytes()
        old = self.receiver.read_bytes()
        previous = hashlib.sha256(old).hexdigest()
        args = ('receiver-update', '--apply')
        self.deny(*args)  # the synthetic bundle is not an approved release
        with patch.dict(api, PREVIOUS_RECEIVERS={previous}, RECEIVER=packaged_receiver):
            self.invoke('receiver-update', '--check')
            self.assertEqual(list(self.config.iterdir()), [self.receiver])
            self.assertEqual(self.receiver.read_bytes(), old)
            self.deny('receiver-update', '--rollback')
            self.invoke(*args)
            saved = self.config/('receive.before-' + api['RECEIVER_DIGEST'])
            self.assertEqual(old, saved.read_bytes())
            self.assertEqual(stat.S_IMODE(saved.stat().st_mode), 0o600)
            self.assertEqual(self.receiver.read_bytes(), packaged_receiver.read_bytes())
            ino = self.receiver.stat().st_ino
            self.invoke(*args)
            self.assertEqual(self.receiver.stat().st_ino, ino)
            self.invoke('receiver-update', '--rollback')
            self.assertEqual(self.receiver.read_bytes(), old)
            self.deny('receiver-update', '--rollback')
            self.invoke(*args)
            saved.write_bytes(b'edited backup')
            self.deny('receiver-update', '--rollback')
            self.assertEqual(self.receiver.read_bytes(), packaged_receiver.read_bytes())
            self.receiver.write_bytes(old)
            self.deny(*args)
            saved.unlink()
            saved.symlink_to(self.auth)
            self.deny(*args)
            saved.unlink()
            self.receiver.write_bytes(old+b'edited')
            self.deny(*args)
            self.assertEqual(self.receiver.read_bytes(), old+b'edited')
            self.assertEqual(self.auth.read_bytes(), auth)
            self.receiver.write_bytes(old)
            self.auth.write_bytes(api['authorization'](public(1), legacy=True))
            self.deny(*args)
            self.assertEqual(self.receiver.read_bytes(), old)

    def test_reject_bad_public_key_or_receiver(self):
        for value in (b'', public(1)+b'\n'+public(2), b'ssh-ed25519 invalid', b'ssh-rsa foo',
                      b'ssh-ed25519 '+base64.b64encode(bytes(51)), public(1)+b'\0'):
            write(self.one, value)
            self.deny('allow', self.one)
            self.deny('pin', ADDRESS, self.one)
        elf = fixture_elf()
        for invalid in (elf[:320], elf.replace(b'apple,j42d', b'wrong'), elf+b'--test-transport',
                        elf.replace(b'\xb7\0', b'\x3e\0'), elf.replace(b'ld-linux', b'notlinux')):
            write(self.build, invalid)
            self.deny('allow', self.two)
        self.assertFalse(self.auth.exists())
        self.assertFalse(self.receiver.exists())

    def test_alternate_receiver_and_local_edits(self):
        candidate = write(self.root/'reviewed', fixture_elf()+b'another release')
        self.invoke('allow', self.one, '--receiver', candidate)
        expected = self.auth.read_bytes()
        self.deny('allow', self.two)
        self.assertEqual(self.auth.read_bytes(), expected)
        self.assertEqual(self.receiver.read_bytes(), candidate.read_bytes())
        self.receiver.unlink()
        self.deny('allow', self.two, '--receiver', candidate)
        self.assertFalse(self.receiver.exists())

    def test_concurrent_authorization_edit_survives(self):
        write(self.auth, b'# unchanged\n')
        real_sync = os.fsync
        def sync(fd):
            real_sync(fd)
            if self.receiver.exists():
                self.auth.write_bytes(b'# local save\n')
        with patch.object(os, 'fsync', sync):
            self.deny('allow', self.one)
        self.assertEqual(self.auth.read_bytes(), b'# local save\n')

    def test_failed_authorization_does_not_leave_new_receiver(self):
        original = api['put']
        def fail_write(path, *args, **kw):
            if path == self.auth:
                raise OSError('write failed')
            return original(path, *args, **kw)
        with patch.dict(api, put=fail_write):
            self.deny('allow', self.one)
        self.assertFalse(self.auth.exists())
        self.assertFalse(self.receiver.exists())

    def test_links_and_shared_writes_refused(self):
        write(self.auth, b'# preserved\n', 0o666)
        self.deny('allow', self.one)
        self.auth.unlink()
        self.auth.symlink_to(self.one)
        self.deny('allow', self.two)
        self.auth.unlink()
        self.receiver.symlink_to(self.build)
        self.deny('allow', self.one)
        self.receiver.unlink()
        (self.config/'host').symlink_to(self.one)
        self.deny('pin', ADDRESS, self.tv)
        self.assertTrue((self.config/'host').is_symlink())
        self.config.chmod(0o777)
        self.deny('allow', self.one)


class TVGuard(unittest.TestCase):
    def test_tv_and_usb_mount_required(self):
        device = os.makedev(43, 2)
        mount = ('11 1 43:2 / / rw,relatime - ext4 /dev/nbd0p2 rw\n'
                 '12 1 0:25 / /dev/usb-ffs/disk rw - functionfs disk rw\n')
        args = ['aarch64', b'apple,j42d\0apple,t7000\0', b'Apple TV HD\0', device, mount]
        api['check_tv'](*args)
        for index, value in ((0, 'x86_64'), (1, b'apple,n61'), (2, b'wrong'), (3, os.makedev(43, 3)),
                             (4, mount.splitlines()[0]), (4, mount.replace('nbd0p2', 'sda2')),
                             (4, mount.replace('rw,', 'ro,')), (4, mount.replace('functionfs', 'tmpfs'))):
            changed = args.copy()
            changed[index] = value
            with self.assertRaises(ValueError):
                api['check_tv'](*changed)

    def test_non_root_before_any_desktop_or_device_access(self):
        for uid, euid in ((0,0), (0,1000), (1000,0)):
            with patch.object(os, 'getuid', return_value=uid), patch.object(os, 'geteuid', return_value=euid):
                with self.assertRaisesRegex(ValueError, 'sudo'):
                    api['desktop'](True)


if __name__ == '__main__':
    os.umask(0o077)
    unittest.main()
