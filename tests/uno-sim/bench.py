import sys, os, re, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from simlib import Sim

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))           # جذر الحزمة (فيه uno و esp32cam)

def default_elf():
    """البرنامج المختبَر: متغيّر البيئة ELF ، وإلا آخر بناء من PlatformIO ، وإلا النسخة الجاهزة المرفقة بالحزمة"""
    for p in (os.path.join(ROOT, 'uno', '.pio', 'build', 'uno', 'firmware.elf'),
              os.path.join(ROOT, 'uno', 'firmware', 'NASSAR_CAR_V2.uno.elf')):
        if os.path.exists(p):
            return p
    sys.exit('لم أجد ملف البرنامج: ابنِ مشروع uno في PlatformIO أو حدّد المسار بـ ELF=/path/firmware.elf')

ELF = os.environ.get('ELF') or default_elf()

PASS = FAIL = 0
def check(name, cond, info=''):
    global PASS, FAIL
    if cond: PASS += 1; print('  ok   ', name, ('— ' + str(info)) if info != '' else '')
    else:    FAIL += 1; print('  FAIL ', name, ('— ' + str(info)) if info != '' else '')

def motors(r):
    """decode TB6612 pins -> (standby, left, right) signed PWM  (A = right wheel, B = left wheel)"""
    pd, pb, t = r['portd'], r['portb'], r['tccr0a']
    stby = (pd >> 3) & 1
    ain, bin_ = (pd >> 7) & 1, pb & 1
    da = r['ocr0b'] if t & 0x20 else (255 if (pd >> 5) & 1 else 0)
    db = r['ocr0a'] if t & 0x80 else (255 if (pd >> 6) & 1 else 0)
    return stby, (db if bin_ else -db), (da if ain else -da)

def ask(s, frame, extra=70):
    """send a frame (as the ESP32 would), run for its 9600-baud transfer time + `extra` ms, return the frames that came back"""
    t0 = s.t_us
    s.tx(frame)
    s.run(len(frame) * 1.05 + extra)
    return [f for _, f in s.frames(since_us=t0)]

def tele(frame):
    return json.loads(frame)

def boot():
    s = Sim(ELF)
    s.run(1500)          # gyro calibration + setup
    return s

def summary():
    print('\nRESULT: %d passed, %d failed' % (PASS, FAIL))
    return FAIL

def hold(s, frame, ms, step=100):
    """keep sending `frame` every `step` ms for `ms` ms (like the app's joystick loop) -> (wheels, last telemetry or {})"""
    n = int(ms // step)
    for _ in range(n):
        s.tx(frame); s.run(len(frame) * 1.05 + max(5, step - len(frame) * 1.05))
    t0 = s.t_us
    st, l, r = motors(s.regs())
    return (l, r)

def tele_now(s):
    fr = ask(s, '{"H":"t","N":19}', 120)
    fr = [f for f in fr if f.startswith('{"m"')]
    return tele(fr[-1]) if fr else {}

class Plant:
    """Very simple differential-drive model closing the loop between the motors and the simulated gyro."""
    def __init__(self, s, k=1.0, drift=0.0):
        self.s, self.k, self.drift, self.true_yaw = s, k, drift, 0.0
    def step(self, ms=10):
        st, l, r = motors(self.s.regs())
        rate = (self.k * (l - r) if st else 0.0) + self.drift     # deg/s, positive = turning right
        self.s.gyro(int(round(-rate * 32)))                         # raw = -32*rate  (firmware: r = -(raw-bias)/32)
        self.s.run(ms)
        self.true_yaw += rate * ms / 1000.0
        return rate
    def run(self, ms, step=10, keepalive=None):
        n = int(ms // step); last = 0
        for i in range(n):
            if keepalive and (i * step) % 100 == 0: self.s.tx(keepalive)
            self.step(step)

class Car:
    """Straight-line model of the car driving toward a wall (v2.1 tests): wheels (PWM) -> true speed (cm/s)
    with a deadband, motor/body lag and TB6612 short-brake; feeds the HC-SR04 model with the true distance."""
    def __init__(self, s, dist, vmax=60.0, dead=40, tau_up=0.15, tau_dn=0.08):
        self.s, self.d, self.vmax, self.dead = s, float(dist), float(vmax), dead
        self.v, self.tau_up, self.tau_dn = 0.0, tau_up, tau_dn
        self.min_d = self.d
        self.log = []                                     # (t_ms, d, v, l, r)
    def vt(self, pwm):
        a = abs(pwm)
        if a <= self.dead: return 0.0
        return (1 if pwm > 0 else -1) * (a - self.dead) / (255.0 - self.dead) * self.vmax
    def step(self, ms=10):
        st, l, r = motors(self.s.regs())
        vt = (self.vt(l) + self.vt(r)) / 2 if st else 0.0
        tau = self.tau_up if abs(vt) > abs(self.v) else self.tau_dn
        self.v += (vt - self.v) * min(1.0, ms / 1000.0 / tau)
        self.d -= self.v * ms / 1000.0
        self.min_d = min(self.min_d, self.d)
        self.s.sonar(max(2, int(round(self.d))))
        self.s.run(ms)
        self.log.append((self.s.t_us / 1000.0, self.d, self.v, l, r))
    def drive(self, ms, thr, steer=0, every=100, step=10):
        """keep sending N10 (like the app's joystick loop) while the world moves"""
        frame = '{"N":10,"D1":%d,"D2":%d}' % (thr, steer)
        for i in range(int(ms // step)):
            if (i * step) % every == 0: self.s.tx(frame)
            self.step(step)

def setp(s, pid, val):
    """N16 write -> returns the value the robot reports back"""
    r = [f for f in ask(s, '{"H":"p","N":16,"D1":%d,"D2":%d}' % (pid, val), 60) if f.startswith('{p_')]
    return int(r[-1][3:-1]) if r and r[-1][3:-1].lstrip('-').isdigit() else None

def sample(s, ms, step=10):
    """record (t_ms, left, right) every `step` ms"""
    out = []
    for _ in range(int(ms // step)):
        s.run(step); st, l, r = motors(s.regs()); out.append((s.t_us / 1000.0, l, r))
    return out
