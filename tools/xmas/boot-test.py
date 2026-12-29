#!/usr/bin/env python3
"""Boots a PureDarwin PC image in QEMU and checks it from the outside.

The image is attached to the bus asked for (sata, ehci or xhci). The kernel log and the console shell are
on the serial port, the screen is saved as pictures. With --io the shell writes files larger than the
page cache can hide, the machine is reset and the checksums are taken again. With --login a password is
typed at the login window, which ends on the desktop. With --sticks FAT32 and exFAT sticks are plugged into the
running system, which has to mount them under /Volumes, read them, write to the FAT32 ones and let go of them.
With --desktop, which needs --login, the pointer and the keyboard work the Finder, the Dock, the right mouse button
and the password dialog, and the shell says what came of it. With --mouse a USB mouse is plugged in, moved, pulled
out and plugged in again. With --off, which needs --login for the password, the system is shut down
at the end with the mouse still in, and the machine has to switch itself off.
With --swap processes hold more memory than the machine has, which must reach the swap files and come back intact.
"""
import argparse, base64, json, os, re, socket, subprocess, sys, threading, time

RAISED = re.compile(rb'uncaught exception|unrecognized selector|does not recognize selector', re.I)
PROMPT = re.compile(rb'user@puredarwin')
BAD = re.compile(rb'panic\(|Queue error|Queued command timeout|I/O error|bulk timeout|bulk transfer timed out|'
                 rb'attempt \d+ failed')


class Machine:
    def __init__(self, a):
        self.a = a
        self.log = b''
        self.shots, self.wanted = [], []
        self.lock = threading.Lock()
        usb = 'xhci' if a.bus != 'ehci' else 'ehci'
        cmd = ['qemu-system-x86_64', '-machine', 'q35,accel=kvm', '-cpu', a.cpu, '-smp', '4', '-m', str(a.mem),
               '-vga', 'std', '-fw_cfg', 'name=opt/ovmf/X-PciMmio64Mb,string=2048',
               '-drive', 'if=pflash,format=raw,unit=0,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
               '-drive', 'if=pflash,format=raw,unit=1,file=' + a.vars,
               '-drive', 'if=none,id=system,format=raw,cache=writeback,file=' + a.disk,
               '-device', 'virtio-net,netdev=net0', '-netdev', 'user,id=net0',
               '-display', 'none', '-serial', 'unix:serial.sock,server,nowait', '-monitor',
               'unix:mon.sock,server,nowait', '-qmp', 'unix:qmp.sock,server,nowait']
        cmd += ['-device', 'qemu-xhci,id=usb'] if usb == 'xhci' else ['-device', 'usb-ehci,id=usb']
        cmd += (['-device', 'ich9-ahci,id=sata', '-device', 'ide-hd,bus=sata.0,drive=system,bootindex=0']
                if a.bus == 'sata' else ['-device', 'usb-storage,bus=usb.0,drive=system,bootindex=0'])
        for i, path in enumerate(a.sticks):
            cmd += ['-drive', f'if=none,id=stick{i},format=raw,cache=writeback,file={path}']
        cmd += ['-device', 'usb-kbd,bus=usb.0', '-device', 'usb-tablet,bus=usb.0']
        self.q = subprocess.Popen(cmd)
        self.ser = self.connect('serial.sock')
        self.mon = self.connect('mon.sock')
        self.qmp = self.connect('qmp.sock').makefile('rw')
        self.qmp.readline()
        self.command('qmp_capabilities')
        threading.Thread(target=self.reader, daemon=True).start()

    @staticmethod
    def connect(path):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(path)
                return s
            except OSError:
                time.sleep(0.1)
        sys.exit('no socket ' + path)

    def reader(self):
        with open(self.a.out + '/serial.log', 'wb', buffering=0) as f:
            while True:
                try:
                    d = self.ser.recv(65536)
                except OSError:
                    return
                if not d:
                    return
                f.write(d)
                with self.lock:
                    self.log += d

    def text(self, start=0):
        with self.lock:
            return self.log[start:]

    def hmp(self, line):
        self.mon.sendall(line.encode() + b'\n')
        time.sleep(0.05)

    def moved(self):
        """What the system disk has read and written so far, as the emulator counts it."""
        out = self.answer('info blockstats')
        m = re.search(r'system[^\n]*?(rd_bytes=\d+ wr_bytes=\d+)', out)
        return m.group(1) if m else out[-300:]

    def wait(self, rx, timeout, start=0):
        rx = re.compile(rx) if isinstance(rx, bytes) else rx
        end = time.time() + timeout
        while time.time() < end:
            m = rx.search(self.text(start))
            if m:
                return m
            if b'panic(' in self.text(start):
                return None
            time.sleep(0.5)
        return None

    def shot(self, name):
        if os.path.exists('shot.ppm'):
            os.unlink('shot.ppm')
        self.hmp('screendump shot.ppm')
        time.sleep(2)
        if os.path.exists('shot.ppm'):
            with open(f'{self.a.out}/{name}.png', 'wb') as f:
                subprocess.run(['pnmtopng', 'shot.ppm'], stdout=f, stderr=subprocess.DEVNULL)
            self.shots.append(name)

    def keep_last(self):
        """Remembers the last three pictures, for the log."""
        self.wanted += [n for n in self.shots[-3:] if n not in self.wanted]

    def show_wanted(self):
        """The pictures of what failed, small and as text: a log can be read where the artifacts cannot be fetched."""
        for name in self.wanted[:12]:
            small = subprocess.run(f"pngtopnm '{self.a.out}/{name}.png' | pnmscale -xsize 800 | pnmtojpeg -quality 45",
                                   shell=True, capture_output=True).stdout
            print(f'PICTURE {name} {base64.b64encode(small).decode()}', flush=True)

    def run(self, cmd, timeout):
        """One shell command on the console, returns its output or None."""
        self.n = getattr(self, 'n', 0) + 1
        start = len(self.text())
        # the marker is split so the echoed command line does not match it
        for c in f"{cmd}; echo PDT''EST{self.n}=$?=\r".encode():
            self.ser.sendall(bytes([c]))
            time.sleep(0.004)
        m = self.wait(b'PDTEST%d=(\\d+)=' % self.n, timeout, start)
        if not m:
            print('no answer:', cmd)
            return None
        out = self.text(start)[:m.start()].decode('utf-8', 'replace')
        print(f'$ {cmd}\n{out[-1500:]}\n[status {m.group(1).decode()}]', flush=True)
        return out if m.group(1) == b'0' else None

    def command(self, name, **arguments):
        self.qmp.write(json.dumps({'execute': name, 'arguments': arguments}) + '\n')
        self.qmp.flush()
        while True:
            answer = json.loads(self.qmp.readline() or '{"error": "closed"}')
            if 'return' in answer or 'error' in answer:
                return answer

    def click(self, x, y, button='left'):
        """A click of the tablet, x and y from 0 to 1 across the screen."""
        def send(*events):
            self.command('input-send-event', events=list(events))
            time.sleep(0.3)

        send(*({'type': 'abs', 'data': {'axis': axis, 'value': int(at * 32767)}} for axis, at in (('x', x), ('y', y))))
        for down in (True, False):
            send({'type': 'btn', 'data': {'down': down, 'button': button}})
        time.sleep(1.5)

    def picture(self, name):
        """Saves a picture and returns its width, height and pixels."""
        self.shot(name)
        with open('shot.ppm', 'rb') as f:
            head, size, depth, pixels = f.read().split(b'\n', 3)
        return (*map(int, size.split()), pixels)

    def key(self, k):
        self.hmp('sendkey ' + k)
        time.sleep(0.25)

    def answer(self, line):
        """A monitor command whose answer is wanted."""
        self.mon.setblocking(False)
        try:
            while self.mon.recv(65536):
                pass
        except OSError:
            pass
        self.mon.setblocking(True)
        self.mon.sendall(line.encode() + b'\n')
        time.sleep(1)
        return self.mon.recv(65536).decode('utf-8', 'replace')

    def stop(self):
        self.hmp('quit')
        self.q.wait(30)


def login(m, start):
    """The console shell after a boot. It asks for the password once the account has one."""
    for _ in range(3):
        got = m.wait(rb'user@puredarwin|login: ?|[Pp]assword: ?', 300, start)
        if not got:
            return False
        if got.group(0).startswith(b'user@'):
            return True
        start += got.end()
        m.ser.sendall(b'user\r' if got.group(0).startswith(b'login') else b'xmas2026\r')
    return bool(m.wait(PROMPT, 60, start))


def stick(m, i, check, name):
    """Plugs stick i in, the volume in it is called STICK<i> and holds the file data."""
    vol = f'/Volumes/STICK{i}'
    m.hmp(f'device_add usb-storage,bus=usb.0,drive=stick{i},id=s{i},removable=on')
    out = m.run(f'n=0; while [ $n -lt 45 ] && ! mount | grep -q {vol}; do sleep 1; n=$((n+1)); done; '
                f'mount; ls -l {vol}', 90)
    if not check(out is not None and f' on {vol} ' in out, name + ': mounted by itself'):
        m.run('ls /dev/disk*; ls -l /System/Library/Filesystems /Volumes; tail -n 60 /var/log/diskarbitrationd.log', 60)
        return
    with open(m.a.sticks[i] + '.sum') as f:
        want = f.read().split()[0]
    out = m.run(f'cat {vol}/data | cksum', 120)
    check(want in (out or ''), name + ': the file on it reads back right')
    if os.path.basename(m.a.sticks[i]).startswith('exfat'):
        # read only so far. The folder many has 300 small files with long names, one of them with accents
        out = m.run(f'echo files $(ls {vol}/many | wc -l) sum $(cat {vol}/many/* | wc -c); '
                    f'touch {vol}/new || echo RE""FUSED', 120)
        check(bool(re.search(r'files\s+300\s+sum\s+1200000\b', out or '')), name + ': a folder of 300 files reads back')
        check('REFUSED' in (out or ''), name + ': writing is refused')
    else:
        out = m.run(f'cp {vol}/data {vol}/copy && sync && cmp {vol}/data {vol}/copy && echo SA""ME', 180)
        check('SAME' in (out or ''), name + ': a file can be written')
    m.run(f'cd /; umount {vol}', 60)
    m.hmp(f'device_del s{i}')
    time.sleep(8)
    out = m.run('ls /Volumes; mount', 30)
    check(out is not None and f' on {vol} ' not in out, name + ': gone after it is pulled out')


def differ(a, b, x0=0.0, y0=0.04, x1=1.0, y1=1.0):
    """How many pixels in a part of the screen are not the same, the menu bar's clock is left out."""
    w, h, one = a
    if b[:2] != (w, h):
        return w * h
    n = 0
    for y in range(int(h * y0), int(h * y1)):
        i, j = (y * w + int(w * x0)) * 3, (y * w + int(w * x1)) * 3
        if one[i:j] != b[2][i:j]:
            n += sum(one[k:k + 3] != b[2][k:k + 3] for k in range(i, j, 3))
    return n


def desktop(m, check):
    def write(text):
        for c in text:
            m.key(c)

    def asking():
        """Whether the password dialog is there."""
        return 'agents 0' not in (m.run('echo agents $(ps ax | grep -c "[S]ecurityAgent")', 30) or 'agents 0')

    def settle(name, seconds=3):
        time.sleep(seconds)
        return m.picture(name)

    # the right button: the Terminal that a new session opens, the desktop, the clock
    before = settle('6-0-desktop')
    for name, x, y in (('Terminal', 0.45, 0.45), ('desktop', 0.75, 0.3), ('clock', 0.97, 0.015)):
        m.click(x, y, 'right')
        check(differ(before, settle(f'6-1-right-{name}')) > 2000, f'the right button opens a menu: {name}')
        m.key('esc')
        time.sleep(1)

    # Finder: another program opens a folder in it, a list, the bars, then a new folder
    m.run('cd; mkdir -p xmas; for a in One Two; do mkdir -p xmas/$a.app; echo $a > xmas/$a.app/data; done; open xmas', 30)
    icons = settle('6-2-finder-icons', 6)
    check(differ(before, icons) > 20000, 'a folder opened by another program shows in Finder')
    m.key('meta_l-2')
    check(differ(icons, settle('6-3-finder-list')) > 2000, 'Finder shows a list')

    # apps into /Applications take the password. The dialog goes small and comes back, a cancel leaves nothing
    m.key('meta_l-a')
    m.key('meta_l-c')
    m.run('open /Applications', 30)
    time.sleep(5)
    m.key('meta_l-v')
    dialog = settle('6-4-password', 6)
    if check(asking(), 'copying into /Applications asks for the password'):
        m.key('meta_l-m')
        small = settle('6-5-password-small')
        check(asking() and differ(dialog, small, 0.3, 0.2, 0.7, 0.9) > 5000, 'the password dialog goes small')
        w, h, _ = small
        m.click(1 - (12 + 140) / w, (28 + 12 + 20) / h)
        check(differ(small, settle('6-6-password-back'), 0.3, 0.2, 0.7, 0.9) > 5000, 'the password dialog comes back')
        m.key('meta_l-w')
        time.sleep(3)
        check(not asking(), 'closing the password dialog cancels at once')
        out = m.run('ls /Applications', 30)
        check(out is not None and 'One.app' not in out and 'Two.app' not in out, 'a cancelled copy leaves nothing')

        # a wrong password, and the right one right after it
        m.click(0.5, 0.5)
        m.key('meta_l-v')
        time.sleep(6)
        write('wrong')
        m.key('ret')
        time.sleep(1)
        settle('6-7-password-wrong', 1)
        write('xmas2026')
        m.key('ret')
        time.sleep(15)
        m.picture('6-8-password-right')
        out = m.run('cat /Applications/One.app/data /Applications/Two.app/data', 30) or ''
        check(bool(re.search(r'One\s+Two', out)), 'the right password after a wrong one is taken and the copy is made')
        check(not asking(), 'the password dialog is gone afterwards')

        # anything that is not an app is refused there, and before a password is typed for it
        m.run('cd; mkdir -p text; echo text > text/a.txt; open text', 30)
        time.sleep(5)
        m.key('meta_l-a')
        m.key('meta_l-c')
        m.run('open /Applications', 30)
        time.sleep(5)
        m.key('meta_l-v')
        settle('6-8-text-refused', 5)
        check(not asking(), 'a text file for /Applications is refused without asking for the password')
        m.key('ret')
        time.sleep(2)

    # the Dock on the left, which the session starts again after a kill, then hidden
    m.key('meta_l-w')
    before = settle('6-9-dock-bottom')
    m.run('defaults write org.puredarwin.Dock Position left; killall -9 Dock', 30)
    left = settle('6-10-dock-left', 15)
    check(differ(before, left, 0, 0.3, 0.05, 0.7) > 2000, 'the Dock stands on the left')
    m.run('defaults write org.puredarwin.Dock AutoHide -bool true; killall -9 Dock', 30)
    hidden = settle('6-11-dock-hidden', 15)
    check(differ(left, hidden, 0, 0.3, 0.05, 0.7) > 2000, 'the Dock hides')
    m.click(0, 0.5)
    check(differ(hidden, settle('6-12-dock-shown'), 0, 0.3, 0.05, 0.7) > 2000, 'the pointer at the edge brings the Dock back')
    m.run('defaults delete org.puredarwin.Dock Position; defaults delete org.puredarwin.Dock AutoHide; killall -9 Dock; '
          'rm -rf ~/xmas ~/text', 30)
    m.key('esc')
    # the Dock draws the picture under Finder's desktop, one that starts later must not cover it
    before = settle('6-13-dock-again', 15)
    m.click(0.92, 0.6, 'right')
    check(differ(before, settle('6-14-right-desktop')) > 2000, 'the desktop has its menu after the Dock started again')
    m.key('esc')
    time.sleep(1)


PANES = ('appearance wallpaper users accessibility boot services kexts session displays network sound power input '
         'clock about').split()


def programs(m, check):
    """Every pane of Settings, then a text that is not saved. None of it may end a program or raise in one."""
    dead = []
    for pane in PANES:
        m.run(f'defaults write org.puredarwin.Settings OpenPane {pane}; open /Applications/Settings.app', 30)
        time.sleep(4)
        m.shot('7-settings-' + pane)
        if 'alive 0' in (m.run('echo alive $(ps ax | grep -c "[S]ettings.app/Contents/MacOS")', 30) or 'alive 0'):
            dead.append(pane)
        m.run('killall Settings', 30)
        time.sleep(1)
    check(not dead, 'the panes of Settings open' + (': not ' + ' '.join(dead) if dead else ''))

    before = m.picture('7-text-0')
    m.run('cd; echo one > note.txt; open note.txt', 30)
    time.sleep(6)
    opened = m.picture('7-text-1-open')
    check(differ(before, opened) > 20000, 'a text file opens in its editor')
    dock = (0.1, 0.92, 0.9, 1.0)
    check(differ(before, opened, *dock) > 4, 'the Dock shows that the editor runs')
    m.key('meta_l-h')
    time.sleep(3)
    check(differ(opened, m.picture('7-text-1-hidden')) > 20000, 'the editor hides')
    m.run('open ~/note.txt', 30)
    time.sleep(4)
    check(differ(before, m.picture('7-text-1-back')) > 20000, 'opening its file again brings the editor back')
    m.key('meta_l-m')
    time.sleep(3)
    check(differ(opened, m.picture('7-text-1-small')) > 20000, 'the editor goes small')
    m.run('open ~/note.txt', 30)
    time.sleep(4)
    check(differ(before, m.picture('7-text-1-restored')) > 20000, 'opening its file again restores the editor')

    # a program that ends with its last window must not take hiding for closing
    alone = m.picture('7-calculator-0')
    m.run('open /Applications/Calculator.app', 30)
    time.sleep(5)
    check(differ(alone, m.picture('7-calculator-1-open')) > 5000, 'the Calculator opens')
    m.key('meta_l-h')
    time.sleep(3)
    hidden = m.picture('7-calculator-2-hidden')
    out = m.run('echo alive $(ps ax | grep -c "[C]alculator.app/Contents/MacOS")', 30) or 'alive 0'
    check(not re.search(r'alive\s+0\b', out), 'the Calculator runs on while it is hidden')
    m.run('open /Applications/Calculator.app', 30)
    time.sleep(4)
    check(differ(hidden, m.picture('7-calculator-3-back')) > 5000, 'opening the Calculator again brings it back')
    m.run('killall Calculator', 30)
    time.sleep(2)
    m.run('open ~/note.txt', 30)        # the keys below are for the editor
    time.sleep(4)
    m.key('x')
    m.key('meta_l-w')
    time.sleep(3)
    asked = m.picture('7-text-2-asks')
    check(differ(opened, asked) > 2000, 'closing a changed text asks first')
    m.key('esc')
    time.sleep(3)
    check(differ(before, m.picture('7-text-3-kept')) > 20000, 'a cancel keeps the window')
    m.run('killall TextEditor; rm -f ~/note.txt', 30)
    time.sleep(5)
    check(differ(before, m.picture('7-text-4-ended'), *dock) < 5, 'the Dock sees the editor end')

    said = m.text()     # before the command below, which has the words in it
    out = m.run('grep -rhiE "unimplemented|uncaught exception|unrecognized selector|does not recognize selector" '
                '/var/log > /tmp/raised 2>/dev/null; cut -c1-300 /tmp/raised | sort | uniq -c | head -n 40; '
                'echo raised $(wc -l < /tmp/raised)', 60)
    for line in said.splitlines():
        if RAISED.search(line):
            print('LOG', line[:300].decode('utf-8', 'replace'))
    check(bool(re.search(r'raised\s+0\b', out or '')) and not RAISED.search(said),
          'no program raised or met a missing method')


def mouse(m, check):
    for turn in ('plugged in', 'plugged in again'):
        m.hmp('device_add usb-mouse,bus=usb.0,id=mouse')
        time.sleep(10)
        mice = m.answer('info mice')
        # the tablet and the PS/2 mouse are there too, the moves have to go to this one
        found = re.search(r'Mouse #(\d+): QEMU HID Mouse', mice)
        if not check(found is not None, f'mouse {turn}: the machine has it'):
            print(mice)
            return
        m.hmp('mouse_set ' + found.group(1))

        def move(x, y, times):
            for _ in range(times):
                m.hmp(f'mouse_move {x} {y}')
            time.sleep(2)

        # the desktop takes the events, so what counts is that the pointer leaves the corner it was sent to
        move(-100, -100, 40)
        corner = m.picture('8-mouse-corner')
        move(20, 20, 10)        # over the Terminal window that a new session opens
        away = m.picture('8-mouse-away')
        check(differ(corner, away, 0, 0, 0.03, 0.05) > 30, f'mouse {turn}: it moves the pointer')
        if not m.a.io:      # after the reset of --io the login window is there, which has no menu
            for down in (True, False):
                m.command('input-send-event', events=[{'type': 'btn', 'data': {'down': down, 'button': 'right'}}])
                time.sleep(0.3)
            time.sleep(3)
            check(differ(away, m.picture('8-mouse-menu')) > 2000, f'mouse {turn}: its right button opens a menu')
            m.key('esc')
        if turn == 'plugged in':
            m.hmp('device_del mouse')
            time.sleep(8)


def power_off(m, check):
    mark = len(m.text())
    m.ser.sendall(b'echo xmas2026 | sudo -S shutdown -h now\r')
    try:
        m.q.wait(120)
        off = True
    except subprocess.TimeoutExpired:
        off = False
        m.shot('6-not-off')
    said = m.text(mark)
    print('--- shutting down\n' + said[-3000:].decode('utf-8', 'replace'), flush=True)
    check(off, 'the machine switches itself off')
    check(said.count(b'stalled pipe') == 0 and said.count(b'PDUSBHIDDevice') < 5, 'no driver repeats itself meanwhile')
    check(b'panic(' not in said and b'power off unavailable' not in said, 'no panic and no fallback on the way')


def swap(m, check):
    """Copies that each hold a piece of a file in memory, together more than there is, and must give it back intact."""
    m.run('sysctl hw.memsize vm.swapfileprefix vm.swapusage; ls -ld /private/var/vm; df -k /', 60)
    # random data, the compressor gains nothing on it. dd holds all of its one block until the reader wakes up, and
    # the readers wake up one after another, so that the machine pages and does not thrash
    n = m.a.mem * 5 // 4 // 100
    m.run('cd; dd if=/dev/urandom of=held bs=1048576 count=100 2>/dev/null; sync; cksum < held > held.sum; '
          'ls -l held; cat held.sum', 600)
    out = m.run(f'for i in $(seq {n}); do ( dd if=held bs=104857600 2>/dev/null | '
                '( sleep $((90 + i * 5)); cksum ) | cmp -s - held.sum && echo in""tact ) & done; sleep 85; '
                'sysctl vm.swapusage; ls -l /private/var/vm; wait', 2400) or ''
    used = re.search(r'used = ([\d.]+)M', out)
    check('swapfile0' in out, 'the kernel made a swap file')
    check(bool(used) and float(used.group(1)) > 50, 'memory was written to swap')
    check(out.count('intact') == n, f'what {n} copies held came back the same')

    # the same with the disk full as well: something has to be killed, and the rest has to go on
    m.run("free=$(df -k / | awk 'END { print int($4 / 1024) }'); "
          'dd if=/dev/zero of=fill bs=1048576 count=$((free - 300)); sync; df -k /', 900)
    total = re.search(r'total = ([\d.]+)M', m.run('sysctl vm.swapusage', 60) or '')
    n = (m.a.mem + int(float(total.group(1)) if total else 0) + 1024) // 100
    mark = len(m.text())
    out = m.run(f'for i in $(seq {n}); do ( dd if=held bs=104857600 2>/dev/null | '
                '( sleep $((90 + i * 5)); cksum ) | cmp -s - held.sum && echo in""tact ) & done; wait', 2400)
    check(out is not None, 'the system goes on when memory and disk are full')
    check(b'out of memory and swap, killing' in m.text(mark), 'the biggest program was killed for it')
    m.run('rm -f held held.sum fill; sysctl vm.swapusage; df -k /', 120)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--disk', required=True)
    p.add_argument('--vars', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--bus', choices=['sata', 'ehci', 'xhci'], default='sata')
    p.add_argument('--mem', type=int, default=4096)
    p.add_argument('--cpu', default='SandyBridge,vendor=GenuineIntel')
    p.add_argument('--io', action='store_true')
    p.add_argument('--login', action='store_true')
    p.add_argument('--desktop', action='store_true')
    p.add_argument('--swap', action='store_true', help='use more memory than there is')
    p.add_argument('--stall', action='store_true', help='make the disk silent for a while, it must recover')
    p.add_argument('--mouse', action='store_true')
    p.add_argument('--off', action='store_true')
    p.add_argument('--sticks', nargs='*', default=[], help='images of sticks to plug in, with a .sum file each')
    a = p.parse_args()
    os.makedirs(a.out, exist_ok=True)
    m = Machine(a)
    bad = []

    def check(ok, what):
        print(('PASS ' if ok else 'FAIL ') + what, flush=True)
        if not ok:
            bad.append(what)
            m.keep_last()
        return ok

    up = check(m.wait(PROMPT, 300), 'the console shell starts')
    if up:
        up = check(m.wait(rb'neuswc: drawing to', 240), 'the desktop server draws')
        time.sleep(30)
    m.shot('1-login')

    if up and a.login:
        for _ in range(2):      # the password and its confirmation
            for c in 'xmas2026':
                m.key(c)
            m.key('ret')
            time.sleep(4)
            m.shot(f'2-password-{_ + 1}')
        time.sleep(40)
        m.shot('3-desktop')
        m.run('ps ax | tail -n 40', 30)
        if a.desktop:
            desktop(m, check)
            programs(m, check)

    if up and a.io:
        m.run('df -k; id; mount', 60)
        ok = True
        # four writers at once keep the queue of the disk full
        ok &= m.run('cd && for i in 1 2 3 4; do dd if=/dev/urandom of=t$i bs=1048576 count=300 2>/dev/null & '
                    'done; wait; sync; ls -l t1 t2 t3 t4', 900) is not None
        ok &= m.run('for i in 1 2 3 4; do cp t$i c$i & done; wait; sync', 900) is not None
        ok &= m.run('for i in 1 2 3 4; do cmp t$i c$i || echo DIFFER; done', 900) is not None
        before = m.run('cksum t1 t2 t3 t4 c1 c2 c3 c4', 900)
        check(ok and before and 'DIFFER' not in m.text().decode('utf-8', 'replace').replace('echo DIFFER', ''),
              'files written by four processes read back equal')
        m.run('sync; sync', 120)
        time.sleep(10)
        mark = len(m.text())
        m.hmp('system_reset')
        if check(login(m, mark), 'the system starts again after a reset'):
            time.sleep(20)
            after = m.run('cd; cksum t1 t2 t3 t4 c1 c2 c3 c4', 900)
            sums = lambda s: re.findall(r'(\d+)\s+(\d+)\s+([tc]\d)\b', s or '')
            print(sums(before), sums(after))
            check(len(sums(before)) == 8 and sums(before) == sums(after),
                  'checksums read from the disk after the reset match')
        m.run('cd; rm -f t1 t2 t3 t4 c1 c2 c3 c4; sync; df -k /', 120)
        m.shot('4-after-reset')

    if up:
        for i, path in enumerate(a.sticks):
            stick(m, i, check, f'stick {i} ({os.path.basename(path)})')
        if a.sticks:
            m.shot('4-sticks')

    if up and a.mouse:
        mouse(m, check)

    if up and a.swap:
        swap(m, check)
        m.shot('4-after-swap')

    stalled = None
    if up and a.stall:
        stalled = len(m.text())
        # at this rate 48 KiB take 12 seconds, longer than the 8 the drivers wait for a read. It must not be much
        # longer: the reset makes the emulator drop the request, and the whole machine stands still until that
        # request is through
        m.hmp('block_set_io_throttle system 4000 0 0 0 0 0')
        threading.Timer(40, lambda: m.hmp('block_set_io_throttle system 0 0 0 0 0 0')).start()
        # what is read may be in memory already, what is written and synced has to reach the disk
        print('disk before:', m.moved(), flush=True)
        ok = m.run('cat /System/Library/Extensions/*/Contents/MacOS/* /usr/lib/*.dylib | cksum; '
                   'cd && dd if=/dev/urandom of=stall bs=1048576 count=32 && cksum stall && sync && cksum stall', 300)
        print('disk after:', m.moved(), flush=True)
        during = m.text(stalled)
        check(ok is not None and b'I/O error' not in during, 'reads and writes finish after the disk was silent')
        check(b'reset recovery' in during, 'the driver ran its reset recovery')

    if up and not a.io:
        time.sleep(60)
    m.shot('5-end')
    log = m.text()
    if stalled is not None:
        log = log[:stalled]     # timeouts are expected after this point
    for line in log.splitlines():
        if BAD.search(line):
            print('LOG', line[:300].decode('utf-8', 'replace'))
    if stalled is not None:
        check(b'panic(' not in m.text(stalled), 'no panic after the disk was silent')
    check(not BAD.search(log), 'no disk or USB errors and no panic in the log')
    if a.bus == 'sata':
        check(b'NCQ On' in log, 'NCQ is on')
    if up and a.off:
        power_off(m, check)
    if m.q.poll() is None:
        m.stop()
    if bad:
        m.show_wanted()
        print('--- end of the serial log\n' + m.text()[-6000:].decode('utf-8', 'replace'))
    print('RESULT', 'failed: ' + ', '.join(bad) if bad else 'passed')
    sys.exit(1 if bad else 0)


main()
