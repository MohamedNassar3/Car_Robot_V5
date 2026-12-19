import subprocess, re, json, os
HERE = os.path.dirname(os.path.abspath(__file__))
HARNESS = os.path.join(HERE, 'harness')

def ensure_harness():
    """يبني harness من harness.c عند أول استعمال (أو إن تغيّر المصدر)"""
    src = os.path.join(HERE, 'harness.c')
    if not os.path.exists(HARNESS) or os.path.getmtime(HARNESS) < os.path.getmtime(src):
        subprocess.check_call(['bash', os.path.join(HERE, 'build_harness.sh')])

class Sim:
    """Drive the simavr harness: act as the ESP32 (UART) and as the physical world (sonar, gyro, battery, key)."""
    def __init__(self, elf, watch=()):
        ensure_harness()
        self.p = subprocess.Popen([HARNESS, elf], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, text=True, bufsize=1)
        for _ in range(40):                      # simavr prints a few loader lines first
            first = self.p.stdout.readline().strip()
            if first == 'READY': break
        assert first == 'READY', first
        self.t_us = 0
        self.rx = []        # (t_us, byte)
        self.pins = []      # (t_us, 'D5', level)
        self.resets = []
        self.dead = None
        self._frame_pos = 0
        for w in watch: self._send('WATCH ' + w)

    def _send(self, s):
        self.p.stdin.write(s + '\n'); self.p.stdin.flush()

    def _read_until(self, prefix):
        out = None
        while True:
            l = self.p.stdout.readline()
            if not l: raise EOFError('harness closed')
            l = l.rstrip('\n')
            if l.startswith('B '):
                _, t, b = l.split(); self.rx.append((int(t), int(b)))
            elif l.startswith('P '):
                _, t, pin, lv = l.split(); self.pins.append((int(t), pin, int(lv)))
            elif l.startswith('RESET'):
                self.resets.append(int(l.split()[1]))
            elif l.startswith('DONE'):
                self.dead = l
            elif l.startswith(prefix):
                return l
            # any other line ignored

    def run(self, ms):
        self._send(f'RUN {ms}')
        l = self._read_until('T ')
        self.t_us = int(l.split()[1])

    def tx(self, data):
        if isinstance(data, str): data = data.encode()
        self._send('TX ' + data.hex())

    def ir(self, code): self._send('IR %x' % code)
    def ir_repeat(self): self._send('IRREP')
    def sp_reset(self): self._send('SPRESET')
    def sonar(self, cm):  self._send(f'SONAR {cm}')
    def adc(self, ch, mv): self._send(f'ADC {ch} {mv}')
    def gyro(self, raw):  self._send(f'GYRO {int(raw)}')
    def gyro_id(self, v): self._send(f'GYROID {v}')
    def pin(self, pn, lv): self._send(f'PIN {pn} {lv}')

    def ee_get(self, off, n):
        self._send(f'EEGET {off} {n}')
        l = self._read_until('EE ')
        return bytes.fromhex(l.split()[1])
    def ee_set(self, off, data): self._send(f'EESET {off} {bytes(data).hex()}')
    def reset(self): self._send('RESET')

    def regs(self):
        self._send('REGS')
        l = self._read_until('REGS')
        return {k: int(v) for k, v in (kv.split('=') for kv in l.split()[1:])}

    def frames(self, since_us=0):
        """Reassemble '{...}' frames from the UART bytes -> list of (t_us_of_closing_brace, text)."""
        out, cur, start = [], '', None
        for t, b in self.rx:
            ch = chr(b)
            if ch == '{': cur = '{'
            elif cur:
                cur += ch
                if ch == '}':
                    if t >= since_us: out.append((t, cur))
                    cur = ''
        return out

    def raw_text(self):
        return ''.join(chr(b) if 32 <= b < 127 or b in (10, 13) else '\\x%02x' % b for _, b in self.rx)

    def close(self):
        try: self._send('QUIT')
        except Exception: pass
        try: self.p.wait(timeout=3)
        except Exception: self.p.kill()
