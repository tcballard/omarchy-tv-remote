"""Run inside tests/test-install --pair only. No keys, addresses or logs leave the namespace."""
import os
from pathlib import Path
import runpy
import select
import socket
import struct
import subprocess as sp
import sys
import time


def require_sandbox():
    if not __debug__:
        raise RuntimeError('Assertions required')
    assert Path.cwd() == Path('/tmp') and not Path('/home').exists()
    assert os.environ['HOME'] == '/tmp/home' and os.environ['XDG_RUNTIME_DIR'] == '/tmp/runtime'
    assert not Path('/dev/uinput').exists() and not os.environ.get('SSH_AUTH_SOCK')
    assert any(line.split()[4] == '/tmp' and ' - tmpfs ' in line
               for line in Path('/proc/self/mountinfo').read_text().splitlines())
    assert all(line.split(':')[0].strip() == 'lo' for line in Path('/proc/net/dev').read_text().splitlines()[2:])
    assert Path('/fixture/check').is_file()


def words(*values):
    return struct.pack('=' + 'I'*len(values), *values)


class Pointer:
    """Drive the same logical controls on a phone surface or desktop panel."""
    def __init__(self, size):
        require_sandbox()
        self.width, self.height, self.left, self.top = {
            '375x667': (375, 667, 0, 0),
            '1280x720': (1280, 720, 887, 42),
        }[size]
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(3)
        display, = [p for p in Path('/tmp/runtime').glob('wayland-*') if p.is_socket()]
        self.socket.connect(str(display))
        self.send(1, 1, words(2))  # registry
        self.send(1, 0, words(3))  # sync
        interface = b'zwlr_virtual_pointer_manager_v1\0'
        manager = None
        while True:
            obj, op = struct.unpack('=II', self.socket.recv(8, socket.MSG_WAITALL))
            data = self.socket.recv((op >> 16)-8, socket.MSG_WAITALL)
            if obj == 3:
                break
            if obj == 2 and op & 65535 == 0 and data[8:8+len(interface)] == interface:
                manager = data[:4]
        assert manager, 'Wayland virtual pointer unavailable'
        self.send(2, 0, manager + words(len(interface)) + interface.ljust((len(interface)+3)//4*4,b'\0') + words(1,4))
        self.send(4, 0, words(0, 5))  # create_virtual_pointer

    def send(self, obj, opcode, data=b''):
        self.socket.sendall(words(obj, ((8 + len(data)) << 16) | opcode) + data)

    def event(self, opcode, *values):
        self.send(5, opcode, words(int(time.monotonic()*1000) & 0xffffffff, *values))
        self.send(5, 4)  # frame
        time.sleep(.055)

    def move(self, x, y):
        self.event(1, self.left+x, self.top+y, self.width, self.height)

    def click(self, x, y):
        self.move(x, y)
        self.event(2, 272, 1)
        self.event(2, 272, 0)

    def swipe(self, x, y, dx, dy):
        self.move(x, y)
        self.event(2, 272, 1)
        self.move(x + dx//2, y + dy//2)
        self.move(x + dx, y + dy)
        self.event(2, 272, 0)


def wait_for(check, label, seconds=5):
    deadline = time.monotonic() + seconds
    while not check():
        if time.monotonic() >= deadline:
            raise AssertionError('Did not reach ' + label)
        time.sleep(.07)


def shell(action):
    return sp.check_output(['omarchy-shell', 'tvremote', action], timeout=4).strip()


def main():
    require_sandbox()
    root = Path(__file__).resolve().parents[1]
    api = runpy.run_path(str(root/'tests/native-openssh'))
    events = runpy.run_path(str(root/'tests/native-paired.py'))
    pair = runpy.run_path(str(root/'bin/pair'))
    assert Path('/usr/bin/ssh').read_text().strip() == api['SHIM'].strip()
    assert b'/dev/uinput' not in Path('/fixture/native-session').read_bytes()
    config = Path.home()/api['CONFIG']
    tv = Path('/tmp/tv')
    for path in (tv/'runtime', tv/api['CONFIG']):
        path.mkdir(parents=True, mode=0o700)
    sp.run(['ssh-keygen','-q','-t','ed25519','-N','','-C','fixture','-f','host'],
           stdout=sp.DEVNULL, stderr=sp.DEVNULL, check=True, timeout=4)
    Path('sshd_config').write_text(api['SERVER'])
    pointer = Pointer(sys.argv[1])
    assert not config.exists()
    assert shell('open') == b'ok'
    wait_for(lambda: shell('status') == b'UNPAIRED', 'welcome panel')
    time.sleep(.3)
    pointer.click(90, 400)
    wait_for(lambda: (config/'id_ed25519.pub').is_file(), 'explicit request')
    time.sleep(.4)
    pointer.click(190, 265)
    request = sp.check_output(['wl-paste', '--no-newline'], stderr=sp.DEVNULL, timeout=3)
    assert request == pair['key']((config/'id_ed25519.pub').read_bytes()), 'incorrect clipboard item'
    # Exercise the authorization function on a tmpfs, with a fresh host identity
    # and a pipe-only substitute for the actual TV input device.
    pair['tv_access'](tv, tv.stat().st_dev, tv/api['CONFIG'], 'allow', request, pair['RECEIVER'])
    (tv/api['CONFIG']).rename(tv/'verified')
    target = tv/api['CONFIG']/'receive'
    target.parent.mkdir(mode=0o700)
    wrapper = api['RECEIVER'].replace('/usr/bin/qemu-aarch64-static -L /sdk -cpu cortex-a57 ', '')
    assert 'exec /fixture/native-session 3\n' in wrapper
    target.write_text(wrapper)
    target.chmod(0o700)
    os.mkfifo(tv/'events', 0o600)
    fd = os.open(tv/'events', os.O_NONBLOCK | os.O_RDONLY)
    response = pair['invitation'](api['ADDRESS'], 'tablet', Path('host.pub').read_bytes())
    sp.run(['wl-copy'], input=response.encode()+b'\n', stdout=sp.DEVNULL,
           stderr=sp.DEVNULL, timeout=3, check=True)
    time.sleep(.18)
    pointer.click(180, 495)  # Paste
    assert not (config/'known_hosts').exists() and not (tv/'sessions').exists()
    pointer.click(300, 495)  # Connect
    wait_for(lambda: (config/'known_hosts').exists(), 'verified TV reply')
    wait_for(lambda: shell('status') == b'READY', 'authenticated controller')
    assert len((tv/'sessions').read_text().splitlines()) == 1
    time.sleep(.3)
    # Give the compositor time to add wtype's newly created virtual keyboard.
    sp.run(['wtype','-s','250','-k','Right','-k','Return','-k','Escape'], check=True, timeout=3)
    time.sleep(.16)
    pointer.click(250,247)
    pointer.click(183,247)
    def check(codes, label):
        events['expect'](fd, b''.join(map(events['tap'], codes)), label)
        time.sleep(.045)
        assert not select.select([fd], [], [], .025)[0], 'extra input after ' + label
    check((106, 28, 1, 106, 28), 'keyboard and buttons')
    assert shell('status') == b'READY'
    pointer.click(162, 45)  # TV menu
    time.sleep(.42)
    pointer.click(221, 532)
    time.sleep(.38)
    pointer.click(206, 285)  # Navigation, Buttons to Swipe
    pointer.click(178, 629)  # Done
    time.sleep(.28)
    sp.run(['grim','/result/panel.png'], check=True)
    for index in range(5):
        for dx, dy, code in ((33,0,106),(-33,0,105),(0,33,108),(0,-33,103)):
            pointer.swipe(183, 225, dx, dy)
            check((code,), 'one step per swipe')
        pointer.click(185, 220)
        check((28,), 'one deliberate selection')
    assert shell('close') == b'ok'
    wait_for(lambda: shell('status') == b'CLOSED', 'closed panel')
    pid = (tv/'sessions').read_text().split()[0]
    wait_for(lambda: not Path('/proc', pid).exists(), 'receiver exit')
    assert os.read(fd, 512) == b'', 'unexpected or duplicate key reports'
    os.close(fd)
    print('PASS public request, verified response, installed controller, OpenSSH, keyboard, 20 swipes, 5 taps and clean close')


if __name__ == '__main__':
    os.umask(0o077)
    main()
