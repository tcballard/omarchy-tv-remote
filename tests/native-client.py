#!/usr/bin/python3 -IB
"""Exercise the unified controller using only a temporary HOME and a pipe transport."""
import argparse
import fcntl
import os
from pathlib import Path
import select
import subprocess
import tempfile
import unittest

FAKE = r'''#!/usr/bin/python3 -B
from pathlib import Path
import os, sys
Path("pid").write_text(str(os.getpid()))
Path("args").write_text("\n".join(sys.argv[1:]))
case = os.getenv("CASE")
if case == "refused":
    sys.stderr.write("tablet@192.168.25.8: Permission denied (publickey).\n")
    sys.exit(255)
if case == "changed":
    sys.stderr.write("Host key verification failed.\n")
    sys.exit(255)
if case == "down":
    sys.stderr.write("Network unreachable\n")
    sys.exit(255)
if case == "bad":
    print("<img src='private'>",flush=True)
    sys.exit()
if case == "slow":
    import time
    time.sleep(.15)
if case=="hang":
    import time
    print("Ready v2",flush=True)
    time.sleep(10)
if case == "updates":
    import time
    for part in Path("updates").read_bytes().split(b"|"):
        sys.stdout.buffer.write(part)
        sys.stdout.flush()
        time.sleep(.025)
    sys.exit()
print("Ready" if case=="legacy" else "Ready v2",flush=True)
if case == "drop":
    sys.exit(255)
Path("sent").write_bytes(sys.stdin.buffer.read())
'''

def validate_build(binary):
    # A production binary rejects this test-only option before configuration.
    # Verify both builds before writing even a dummy pairing record.
    with tempfile.TemporaryDirectory() as empty:
        built = subprocess.run([binary, "--test-transport"], cwd=empty, env={"HOME": empty, "PATH": empty},
                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=3)
        if built.returncode or built.stdout != b"TEST CONTROLLER\n" or built.stderr:
            raise SystemExit("Expected -DTVREMOTE_TEST_TRANSPORT controller build")


class Link(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.home = Path(temp.name)
        self.config = self.home/'.config/omarchy-tv-remote'
        self.config.mkdir(parents=True)
        for name, data in [('host', '192.168.25.8\n'), ('known_hosts', 'omarchy-tv ssh-ed25519 fake\n'),
                           ('id_ed25519', 'dummy')]:
            path = self.config/name
            path.write_text(data)
            path.chmod(0o600)
        fake = self.home/'ssh'
        fake.write_text(FAKE)
        fake.chmod(0o700)

    def spawn(self, case='', ui_v2=True):
        # No fallback to the machine's ssh.
        env = dict(HOME=str(self.home), PATH=str(self.home), CASE=case, ORCHARD_HOST='ignored.invalid', ORCHARD_SSH_KEY='/unused')
        p = subprocess.Popen([HELPER] + (['--ui-v2'] if ui_v2 else []), cwd=self.home, env=env, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE,bufsize=0)
        self.addCleanup(self.cleanup, p)
        return p

    def cleanup(self,p):
        if p.poll() is None:
            p.kill()
        p.communicate(timeout=2)

    def status(self,p):
        self.assertTrue(select.select([p.stdout],[],[],2)[0])
        return p.stdout.readline()

    def test_one_session(self):
        p = self.spawn()
        self.assertEqual(self.status(p), b'READY\n')
        commands = b'Left Right Up Down Select Back Home Apps Controls Play Quieter Louder'.replace(b' ',b'\n')+b'\n'
        self.assertEqual(p.communicate(commands,timeout=2), (b'',b''))
        self.assertEqual(p.returncode,0)
        self.assertEqual((self.home/'sent').read_bytes(),commands)
        args = (self.home/'args').read_text().splitlines()
        self.assertEqual(args[-2:], ['tablet@192.168.25.8','tv-remote-v2'])
        for opt in ['-T','-oBatchMode=yes','-oClearAllForwardings=yes','-oIdentityAgent=none',
                    '-oStrictHostKeyChecking=yes','-oPreferredAuthentications=publickey',
                    '-oHostKeyAlias=omarchy-tv','-oGlobalKnownHostsFile=none',
                    '-oUserKnownHostsFile='+str(self.config/'known_hosts')]:
            self.assertIn(opt,args)

    def test_keyboard(self):
        self.assertEqual(self.updates(b'Ready v|2\nKey|board 123456789abc\nTyped\nRejected\nKeyboard off\n'),
                         b'READY\nKeyboard 123456789abc\nTyped\nRejected\nKeyboard off\nOFFLINE\n')
        p=self.spawn()
        self.assertEqual(self.status(p),b'READY\n')
        line=b'Text 123456789abc 0 '+b'%E2%82%AC'*180+b'\n'
        self.assertEqual(p.communicate(line,timeout=3),(b'',b''))
        self.assertEqual((self.home/'sent').read_bytes(),line)

    def test_configuration(self):
        for bad in ['8.8.8.8','127.0.0.1','-oProxyCommand=bad','192.168.25.8\n192.168.25.9']:
            (self.config/'host').write_text(bad)
            self.assertEqual(self.status(self.spawn()),b'UNTRUSTED\n')
        (self.config/'host').write_text('10.0.0.2')
        (self.config/'id_ed25519').chmod(0o644)
        self.assertEqual(self.status(self.spawn()),b'UNTRUSTED\n')
        (self.config/'id_ed25519').chmod(0o600)
        (self.config/'known_hosts').write_text('* ssh-ed25519 dummy')
        self.assertEqual(self.status(self.spawn()),b'UNTRUSTED\n')
        (self.config/'known_hosts').unlink()
        self.assertEqual(self.status(self.spawn()),b'UNPAIRED\n')
        self.assertFalse((self.home/'args').exists())

    def test_pairing_in_progress(self):
        lock = os.open(self.config, os.O_RDONLY | os.O_DIRECTORY)
        self.addCleanup(os.close, lock)
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        # bin/pair can be holding the old host aside while changing the login.
        for held in (False, True):
            if held:
                (self.config/'host').unlink()
                (self.config/'user').write_text('viewer\n')
            child = self.spawn()
            self.assertEqual(self.status(child), b'OFFLINE\n')
            self.assertEqual(child.wait(timeout=2), 1)
            self.assertFalse((self.home/'args').exists())
        (self.config/'host').write_text('10.0.0.10\n')
        fcntl.flock(lock, fcntl.LOCK_UN)
        child = self.spawn()
        self.assertEqual(self.status(child), b'READY\n')
        self.assertEqual((self.home/'args').read_text().splitlines()[-2], 'viewer@10.0.0.10')
        self.assertEqual(child.communicate(timeout=2), (b'', b''))

    def test_shared_lock_released_before_session(self):
        lock = os.open(self.config, os.O_RDONLY | os.O_DIRECTORY)
        self.addCleanup(os.close, lock)
        fcntl.flock(lock, fcntl.LOCK_SH | fcntl.LOCK_NB)
        child = self.spawn()
        self.assertEqual(self.status(child), b'READY\n')
        # A connected controller must never hold up later pairing operations.
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        self.assertEqual(child.communicate(b'Left\n', timeout=2), (b'', b''))
        self.assertEqual((self.home/'sent').read_bytes(), b'Left\n')

    def test_semantic_buttons(self):
        p = self.spawn()
        self.assertEqual(self.status(p), b'READY\n')
        commands = (b'Mute Context Rewind Forward Info Captions Previous Next Queue Guide '
                    b'ChannelDown ChannelUp Rotate BrowserBack BrowserForward Refresh').replace(b' ', b'\n')+b'\n'
        self.assertEqual(p.communicate(commands,timeout=2),(b'',b''))
        self.assertEqual((self.home/'sent').read_bytes(), commands)

    def updates(self, packet):
        (self.home/'updates').write_bytes(packet)
        p = self.spawn('updates')
        p.wait(timeout=3)
        out, err = p.communicate()
        self.assertEqual(err, b'')
        return out

    def test_status_updates(self):
        states = b''.join(b'State '+context+b' '+audio+b'\n'
                          for context in b'Home Video Music Live Photos Browser'.split()
                          for audio in b'Muted Sound None'.split())
        theme = b'Theme #0abC12 #aabbcc #FEFEFE\n'
        self.assertEqual(self.updates(b'Rea|dy\n'+states[:9]+b'|'+states[9:]+theme[:8]+b'|'+theme[8:]),
                         b'READY\n'+states.replace(b'State ',b'STATE ')+theme.replace(b'Theme ',b'THEME ')+b'OFFLINE\n')

    def test_streamhub_capabilities(self):
        lines = (b'State Home None 0\nKeyboard 123456789abc search\nKeyboard 123456789abc query\n'
                 b'Keyboard off\nState Video Sound 3\nState Video Sound 63\n')
        self.assertEqual(self.updates(b'Ready v2\n'+lines[:40]+b'|'+lines[40:]),
                         b'READY\n'+lines.replace(b'State ',b'STATE ')+b'OFFLINE\n')

    def test_retained_v1_qml_only_gets_v1_state(self):
        (self.home/'updates').write_bytes(b'Ready v2\nState Video Sound 63\nKeyboard 123456789abc search\n'
                                         b'Keyboard off\nState Home None 0\nState Browser Sound 39\n')
        p = self.spawn('updates', ui_v2=False)
        p.wait(timeout=3)
        self.assertEqual(p.communicate(), (b'READY\nSTATE Video Sound\nSTATE Home None\nSTATE Browser Sound\nOFFLINE\n', b''))
        p = self.spawn(ui_v2=False)
        self.assertEqual(self.status(p), b'READY\n')
        self.assertEqual(p.communicate(b'Right\n',timeout=2), (b'',b''))
        self.assertEqual((self.home/'sent').read_bytes(),b'Right\n')

    def test_legacy_receiver_cannot_grant_typing(self):
        self.assertEqual(self.updates(b'Ready\nState Home Sound\nKeyboard 123456789abc masked\n'),
                         b'READY\nSTATE Home Sound\nOFFLINE\n')
        p=self.spawn('legacy')
        self.assertEqual(self.status(p), b'READY\n')
        self.assertEqual(p.communicate(b'Left\n',timeout=2), (b'',b''))
        self.assertEqual((self.home/'sent').read_bytes(),b'Left\n')
        p=self.spawn('legacy')
        self.assertEqual(self.status(p), b'READY\n')
        self.assertEqual(p.communicate(b'Text 123456789abc 1 x\n',timeout=2), (b'ERROR\n',b''))
        self.assertEqual((self.home/'sent').read_bytes(),b'')

    def test_status_input_is_strict(self):
        self.assertEqual(self.updates(b'State Video Sound\n'), b'ERROR\n')
        for bad in (b'Ready\n', b'State App Sound\n', b'State Home Unknown\n',
                    b'State Home  None\n', b'State Home None <tag>\n',
                    b'Theme #123456 #123456 #12345z\n', b'Theme #123456 #123456\n',
                    b'Theme #123456 #123456 #123456X\n', b'Theme #123456 #123456 #123456\xff',
                    b'State Video None 64\n', b'State Video None 01\n', b'State Video None -1\n',
                    b'Keyboard 123456789abc password\n', b'Mute\n', b'X'*64):
            with self.subTest(bad=bad):
                self.assertEqual(self.updates(b'Ready\n'+bad), b'READY\nERROR\n')

    def test_untrusted_input(self):
        p=self.spawn()
        self.assertEqual(self.status(p),b'READY\n')
        self.assertEqual(p.communicate(b'Select;foo\n',timeout=2),(b'ERROR\n',b''))
        self.assertEqual((self.home/'sent').read_bytes(),b'')

    def test_no_command_replay(self):
        p=self.spawn('slow')
        p.stdin.write(b'Select\n')
        p.stdin.flush()
        self.assertEqual(self.status(p),b'READY\n')
        self.assertEqual(p.communicate(b'Back\n',timeout=2),(b'',b''))
        self.assertEqual((self.home/'sent').read_bytes(),b'Back\n')

    def test_diagnostics_never_leak(self):
        for case, expected in [('down','OFFLINE'),('refused','UNTRUSTED'),('changed','UNTRUSTED'),
                               ('bad','ERROR'),('drop','READY\nOFFLINE')]:
            with self.subTest(case=case):
                p=self.spawn(case)
                p.wait(timeout=2)
                self.assertEqual(p.communicate(),((expected+'\n').encode(),b''))


    def test_no_replay_across_partial_handshake(self):
        child = self.spawn("slow")
        child.stdin.write(b"Left\n"*250 + b"Se")
        self.assertEqual(self.status(child), b"READY\n")
        self.assertEqual(child.communicate(b"lect\nBack\n", timeout=3), (b"", b""))
        self.assertEqual((self.home/"sent").read_bytes(), b"Back\n")

    def test_strict_frames(self):
        for frame in (b"Text 123456789abc 0 " + b"x"*2371, b"Text 123456789abc 2 x",
                      b"Edit 123456789abC", b"Text 123456789abc 1 a b", b"Right\x00", b"x"*2401):
            child = self.spawn()
            self.assertEqual(self.status(child), b"READY\n")
            self.assertEqual(child.communicate(frame+b"\n", timeout=3), (b"ERROR\n", b""))
            self.assertEqual((self.home/"sent").read_bytes(), b"")

    def test_termination_and_backpressure(self):
        for terminate in (True, False):
            child = self.spawn("hang")
            self.assertEqual(self.status(child), b"READY\n")
            pid = int((self.home/"pid").read_text())
            if terminate:
                child.terminate()
                self.assertEqual(child.communicate(timeout=3), (b"", b""))
            else:
                frames = (b"Text 123456789abc 1 "+b"x"*2370+b"\n")*128
                self.assertEqual(child.communicate(frames, timeout=4), (b"OFFLINE\n", b""))
            self.assertFalse(Path(f"/proc/{pid}").exists())


    def test_custom_account_and_network(self):
        user = self.config/'user'
        user.write_text('viewer_1\n')
        (self.config/'host').write_text('172.19.6.1\n')
        child = self.spawn()
        self.assertEqual(self.status(child), b'READY\n')
        self.assertEqual(child.communicate(timeout=3), (b'', b''))
        args = (self.home/'args').read_text().splitlines()
        self.assertEqual(args[-2:], ['viewer_1@172.19.6.1','tv-remote-v2'])
        self.assertNotIn('ignored.invalid', '\n'.join(args))
        self.assertIn('-oHostKeyAlgorithms=ssh-ed25519', args)
        self.assertIn('-oIdentitiesOnly=yes',args)

    def test_account_rejections(self):
        user = self.config/'user'
        for invalid in ('', '\n','root', 'user name', '-p', 'one@two', 'hello\nviewer', 'abc\0def', 'a'*33):
            user.write_text(invalid)
            self.assertEqual(self.status(self.spawn()), b'UNTRUSTED\n')
        user.write_text('viewer\n')
        user.chmod(0o666)
        self.assertEqual(self.status(self.spawn()), b'UNTRUSTED\n')
        user.unlink()
        user.symlink_to(self.config/'missing')
        self.assertEqual(self.status(self.spawn()), b'UNTRUSTED\n')
        self.assertFalse((self.home/'args').exists())

    def test_linked_key_not_accepted(self):
        os.link(self.config/'id_ed25519', self.home/'alias')
        self.assertEqual(self.status(self.spawn()), b'UNTRUSTED\n')
        self.assertFalse((self.home/'args').exists())

    def test_all_capability_bits(self):
        states = b"".join(f"State Browser Sound {i}\n".encode() for i in range(64))
        self.assertEqual(self.updates(b"Ready v2\n"+states),
                         b"READY\n"+states.replace(b"State", b"STATE")+b"OFFLINE\n")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('controller', type=Path)
    args = parser.parse_args()
    os.umask(0o077)
    HELPER = args.controller.resolve(strict=True)
    validate_build(HELPER)
    unittest.main(argv=['native-client'])
