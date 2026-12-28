#!/usr/bin/env python3
"""Boots a PureDarwin PC image in QEMU and checks it from the outside.

The image is attached to the bus asked for (sata, ehci or xhci). The kernel log and the console shell are
on the serial port, the screen is saved as pictures. With --io the shell writes files larger than the
page cache can hide, the machine is reset and the checksums are taken again. With --login a password is
typed at the login window, which ends on the desktop.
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

    def stop(self):
        self.hmp('quit')
        self.q.wait(30)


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
        if check(m.wait(PROMPT, 300, mark), 'the system starts again after a reset'):
            time.sleep(20)
            after = m.run('cd; cksum t1 t2 t3 t4 c1 c2 c3 c4', 900)
            sums = lambda s: re.findall(r'(\d+)\s+(\d+)\s+([tc]\d)\b', s or '')
            print(sums(before), sums(after))
            check(len(sums(before)) == 8 and sums(before) == sums(after),
                  'checksums read from the disk after the reset match')
        m.shot('4-after-reset')

    stalled = None
    if up and a.stall:
        stalled = len(m.text())
        m.hmp('block_set_io_throttle system 0 0 0 1 0 0')
        threading.Timer(25, lambda: m.hmp('block_set_io_throttle system 0 0 0 0 0 0')).start()
        # files nothing has read yet, so the reads reach the disk
        ok = m.run('cat /System/Library/Extensions/*/Contents/MacOS/* | cksum; ls -lR /usr/lib /usr/share | cksum', 240)
        during = m.text(stalled)
        check(ok is not None and b'I/O error' not in during, 'reads finish after the disk was silent')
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
    m.stop()
    print('RESULT', 'failed: ' + ', '.join(bad) if bad else 'passed')
    sys.exit(1 if bad else 0)


main()
