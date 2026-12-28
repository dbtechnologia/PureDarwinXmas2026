#!/usr/bin/env python3
"""Boots a PureDarwin PC image in QEMU and checks it from the outside.

The image is attached to the bus asked for (sata, ehci or xhci). The kernel log and the console shell are
on the serial port, the screen is saved as pictures. With --io the shell writes files larger than the
page cache can hide, the machine is reset and the checksums are taken again. With --login a password is
typed at the login window, which ends on the desktop. With --sticks FAT32 and exFAT sticks are plugged into the
running system, which has to mount them under /Volumes, read them, write to the FAT32 ones and let go of them.
With --mouse a USB mouse is plugged in, moved, pulled out and plugged in again. With --off, which needs --login for
the password, the system is shut down at the end with the mouse still in, and the machine has to switch itself off.
"""
import argparse, os, re, socket, subprocess, sys, threading, time

PROMPT = re.compile(rb'user@puredarwin')
BAD = re.compile(rb'panic\(|Queue error|Queued command timeout|I/O error|bulk timeout|bulk transfer timed out|'
                 rb'attempt \d+ failed')


class Machine:
    def __init__(self, a):
        self.a = a
        self.log = b''
        self.lock = threading.Lock()
        usb = 'xhci' if a.bus != 'ehci' else 'ehci'
        cmd = ['qemu-system-x86_64', '-machine', 'q35,accel=kvm', '-cpu', a.cpu, '-smp', '4', '-m', str(a.mem),
               '-vga', 'std', '-fw_cfg', 'name=opt/ovmf/X-PciMmio64Mb,string=2048',
               '-drive', 'if=pflash,format=raw,unit=0,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
               '-drive', 'if=pflash,format=raw,unit=1,file=' + a.vars,
               '-drive', 'if=none,id=system,format=raw,cache=writeback,file=' + a.disk,
               '-device', 'virtio-net,netdev=net0', '-netdev', 'user,id=net0',
               '-display', 'none', '-serial', 'unix:serial.sock,server,nowait', '-monitor',
               'unix:mon.sock,server,nowait']
        cmd += ['-device', 'qemu-xhci,id=usb'] if usb == 'xhci' else ['-device', 'usb-ehci,id=usb']
        cmd += (['-device', 'ich9-ahci,id=sata', '-device', 'ide-hd,bus=sata.0,drive=system,bootindex=0']
                if a.bus == 'sata' else ['-device', 'usb-storage,bus=usb.0,drive=system,bootindex=0'])
        for i, path in enumerate(a.sticks):
            cmd += ['-drive', f'if=none,id=stick{i},format=raw,cache=writeback,file={path}']
        cmd += ['-device', 'usb-kbd,bus=usb.0', '-device', 'usb-tablet,bus=usb.0']
        self.q = subprocess.Popen(cmd)
        self.ser = self.connect('serial.sock')
        self.mon = self.connect('mon.sock')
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


def mouse(m, check):
    for turn in ('plugged in', 'plugged in again'):
        m.hmp('device_add usb-mouse,bus=usb.0,id=mouse')
        time.sleep(10)
        mice = m.answer('info mice')
        # the tablet and the PS/2 mouse are there too, the moves have to go to this one
        found = re.search(r'Mouse #(\d+): QEMU USB Mouse', mice)
        if not check(found is not None, f'mouse {turn}: the machine has it'):
            print(mice)
            return
        m.hmp('mouse_set ' + found.group(1))

        def move():
            for _ in range(60):
                m.hmp('mouse_move 5 3')
                time.sleep(0.05)
            for buttons in (1, 0) * 5:
                m.hmp(f'mouse_button {buttons}')
                time.sleep(0.1)

        threading.Timer(4, move).start()
        # the desktop reads the same queue, so only a part of the events is seen here
        out = m.run('mousemon & p=$!; sleep 16; kill $p', 60) or ''
        check(bool(re.search(r'dx=[1-9]\d* dy=[1-9]', out)), f'mouse {turn}: its moves arrive')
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
        m.shot('4-after-reset')

    if up:
        for i, path in enumerate(a.sticks):
            stick(m, i, check, f'stick {i} ({os.path.basename(path)})')
        if a.sticks:
            m.shot('4-sticks')

    if up and a.mouse:
        mouse(m, check)

    stalled = None
    if up and a.stall:
        stalled = len(m.text())
        # 512 bytes a second: the read after the next one gets no answer until the limit goes away. A limit on
        # the number of reads only makes each take a second. The drivers wait 8 seconds for a read and 20 for a write
        m.hmp('block_set_io_throttle system 512 0 0 0 0 0')
        threading.Timer(32, lambda: m.hmp('block_set_io_throttle system 0 0 0 0 0 0')).start()
        # what is read may be in memory already, what is written and synced has to reach the disk
        print('disk before:', m.moved(), flush=True)
        ok = m.run('cd && dd if=/dev/urandom of=stall bs=1048576 count=32 && cksum stall && sync && cksum stall; '
                   'cat /System/Library/Extensions/*/Contents/MacOS/* | cksum', 240)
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
    check(not BAD.search(log), 'no disk or USB errors and no panic in the log')
    if a.bus == 'sata':
        check(b'NCQ On' in log, 'NCQ is on')
    if up and a.off:
        power_off(m, check)
    if m.q.poll() is None:
        m.stop()
    if bad:
        print('--- end of the serial log\n' + m.text()[-6000:].decode('utf-8', 'replace'))
    print('RESULT', 'failed: ' + ', '.join(bad) if bad else 'passed')
    sys.exit(1 if bad else 0)


main()
