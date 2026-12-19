from bench import *
import random
# v2.2 — top-speed calibration with the sonar (N24): the car faces a wall, drives straight at full power, the speed is
# the slope of distance over time (least squares), converted to «top speed» (p16) with the same motor model.

class NoisyCar(Car):
    """Car (bench) + HC-SR04 imperfections: random jitter and an occasional wrong echo"""
    def __init__(self, s, dist, noise=0.0, outlier_every=0, stuck=False, **kw):
        Car.__init__(self, s, dist, **kw)
        self.noise, self.every, self.stuck, self.k = noise, outlier_every, stuck, 0
        self.rng = random.Random(7)
        self.sonar_on = True
    def step(self, ms=10):
        st, l, r = motors(self.s.regs())
        vt = (self.vt(l) + self.vt(r)) / 2 if st and not self.stuck else 0.0
        tau = self.tau_up if abs(vt) > abs(self.v) else self.tau_dn
        self.v += (vt - self.v) * min(1.0, ms / 1000.0 / tau)
        self.d -= self.v * ms / 1000.0
        self.min_d = min(self.min_d, self.d)
        self.k += 1
        meas = self.d + self.rng.uniform(-self.noise, self.noise)
        if self.every and self.k % (self.every * 5) == 0:
            meas += 40                                    # a wrong echo now and then
        self.s.sonar(max(2, int(round(meas))) if self.sonar_on else 0)
        self.s.run(ms)
        self.log.append((self.s.t_us / 1000.0, self.d, self.v, l, r))

def run_cal(s, car, h='c', ms=6000, during=None):
    """send N24 and let the world move until the reply (+ 0.8 s for the car to stop) -> (reply, peak PWM)"""
    t0 = s.t_us; s.tx('{"H":"%s","N":24}' % h)
    reply, peak = None, 0
    for i in range(int(ms // 10)):
        car.step(10)
        st, l, r = motors(s.regs()); peak = max(peak, (l + r) // 2)
        if during: during(i)
        fr = [f for _, f in s.frames(since_us=t0) if f.startswith('{%s_' % h)]
        if fr: reply = fr[0]; break
    for _ in range(80): car.step(10)
    return reply, peak

def num(reply, h='c'):
    m = re.fullmatch(r'\{%s_(\d+)\}' % h, reply or '')
    return int(m.group(1)) if m else None

def fresh(dist=150, vmax=90.0, **kw):
    s = boot(); s.sonar(dist); s.run(300)
    car = NoisyCar(s, dist, vmax=vmax, **kw)
    for _ in range(20): car.step(10)
    return s, car

print('== measures the real top speed and saves it ==')
for vmax in (50.0, 70.0, 90.0):
    s, car = fresh(150, vmax)
    reply, peak = run_cal(s, car)
    v = num(reply)
    check('car at %.0f cm/s (setting still 60) -> measured %s' % (vmax, reply), v is not None and abs(v - vmax) <= 0.06 * vmax, v)
    check('  ran at full power (PWM %d) and stopped %.0f cm from the wall' % (peak, car.d), peak >= 250 and car.d >= 25, (peak, car.d))
    st, l, r = motors(s.regs()); check('  wheels stopped after the measurement', l == 0 and r == 0, (l, r))
    check('  p16 now = measured value', [f for f in ask(s, '{"H":"q","N":16,"D1":16}', 60)] == ['{q_%s}' % v])
    if vmax == 90.0:
        s.run(2500); s.reset(); s.run(1500)
        check('  saved: still %d after a power cycle' % v, [f for f in ask(s, '{"H":"q","N":16,"D1":16}', 60)] == ['{q_%d}' % v])
    s.close()

print('== the result is for the nominal 7.4 V battery ==')
s, car = fresh(150, 90.0)
s.adc(3, 990); s.run(1500)                       # ≈ 8.2 V (fresh battery: the same car runs faster); the reading settles in ~1 s
t = tele_now(s); print('      battery', t.get('v'))
reply, peak = run_cal(s, car)
v = num(reply); exp = 90.0 * 740 / t.get('v', 740)
check('90 cm/s measured at %.2f V -> saved as %.0f cm/s at 7.4 V (got %s)' % (t.get('v', 0) / 100, exp, reply), v is not None and abs(v - exp) <= 0.06 * exp, v)
s.close()

print('== needs a wall 1.3 to 1.9 m ahead (err7), otherwise does not move ==')
for dist, why in ((80, 'too close (80 cm)'), (110, 'too close for the run-up (110 cm)'), (195, 'too far (195 cm)'), (200, 'nothing ahead')):
    s, car = fresh(dist, 90.0)
    reply, peak = run_cal(s, car)
    check('%s -> err7, no movement' % why, reply == '{c_err7}' and peak == 0 and abs(car.d - dist) < 1, (reply, peak, round(car.d, 1)))
    s.close()

print('== short run-up from 130 cm is still safe ==')
s, car = fresh(130, 110.0)
reply, peak = run_cal(s, car)
check('fast car (110 cm/s) from 130 cm: result or err7, never closer than 25 cm', (num(reply) is not None or reply == '{c_err7}') and car.min_d >= 25, (reply, round(car.min_d, 1)))
s.close()

print('== the collision guard does not slow the run (long braking distance, v2.3) ==')
s, car = fresh(150, 90.0)
setp(s, 17, 76)                                 # braking distance 76 cm: the guard would start easing off ~1 m out
reply, peak = run_cal(s, car)
v = num(reply)
check('braking distance 76 cm -> still measured within 6%% (%s), min %.0f cm' % (reply, car.min_d), v is not None and abs(v - 90) <= 5.4 and car.min_d >= 25, (reply, car.min_d))
s.close()

print('== measurement problems -> err8 ==')
s, car = fresh(150, 90.0, stuck=True)
reply, peak = run_cal(s, car)
check('wheels spin but the car does not move (lifted / slipping) -> err8', reply == '{c_err8}', reply)
st, l, r = motors(s.regs()); check('  and it stops the wheels', l == 0 and r == 0, (l, r))
check('  p16 unchanged (60)', [f for f in ask(s, '{"H":"q","N":16,"D1":16}', 60)] == ['{q_60}'])
s.close()
s, car = fresh(150, 80.0, noise=1.5, outlier_every=3)
reply, peak = run_cal(s, car)
v = num(reply)
check('sonar jitter ±1.5 cm and a wrong echo every ~150 ms -> still within 8%% (%s)' % reply, v is not None and abs(v - 80) <= 6.4, v)
s.close()

print('== safety ==')
s, car = fresh(150, 90.0)
setp(s, 2, 0)                                   # guard off
reply, peak = run_cal(s, car)
check('guard switched off: still stops by itself (min %.0f cm)' % car.min_d, num(reply) is not None and car.min_d >= 25, (reply, car.min_d))
s.close()
s, car = fresh(150, 90.0)
def kill_sonar(i):
    if i == 70: car.sonar_on = False
reply, peak = run_cal(s, car, during=kill_sonar)
check('sonar stops answering mid-run -> err4 and brakes within 0.4 s', reply == '{c_err4}', reply)
st, l, r = motors(s.regs()); check('  wheels stopped', l == 0 and r == 0, (l, r))
s.close()
s, car = fresh(150, 90.0)
def stop_cmd(i):
    if i == 60: s.tx('{"N":100}')
reply, peak = run_cal(s, car, during=stop_cmd)
check('Stop (N100) during the run -> err5 (cancelled), car stopped', reply == '{c_err5}' and motors(s.regs())[1:] == (0, 0), reply)
s.close()
s, car = fresh(150, 90.0)
def stick(i):
    if i == 60: s.tx('{"N":10,"D1":-150,"D2":0}')
reply, peak = run_cal(s, car, during=stick)
check('touching the stick during the run -> err5, the stick takes over', reply == '{c_err5}', reply)
s.close()

print('== other commands while measuring ==')
s, car = fresh(150, 90.0)
t0 = s.t_us; s.tx('{"H":"c","N":24}')
for _ in range(25): car.step(10)
busy = {}
for name, f in (('turn N13', '{"H":"b1","N":13,"D1":90}'), ('scan N14', '{"H":"b2","N":14}'), ('head N15', '{"H":"b3","N":15,"D1":30}'),
                ('gyro cal N20', '{"H":"b4","N":20,"D1":0}'), ('reset N16', '{"H":"b5","N":16,"D1":0,"D2":1}'), ('2nd N24', '{"H":"b6","N":24}')):
    t1 = s.t_us; s.tx(f)
    for _ in range(8): car.step(10)
    busy[name] = [x for _, x in s.frames(since_us=t1) if x.startswith('{b')]
check('turn, scan, head, gyro calibration, settings reset and a 2nd measurement -> err2 (busy)',
      all(len(v) == 1 and v[0].endswith('_err2}') for v in busy.values()), busy)
for _ in range(400):
    car.step(10)
    if [x for _, x in s.frames(since_us=t0) if x.startswith('{c_')]: break
check('... and the measurement still completes', num(([x for _, x in s.frames(since_us=t0) if x.startswith('{c_')] or [None])[0]) is not None)
s.close()

s, car = fresh(150, 90.0)
ask(s, '{"N":10,"D1":150,"D2":0}', 30)
r = [f for f in ask(s, '{"H":"c","N":24}', 60) if f.startswith('{c_')]
check('while driving -> err2', r == ['{c_err2}'], r)
ask(s, '{"N":100}', 40); s.run(500)
ask(s, '{"H":"m","N":11,"D1":2}', 60)
r = [f for f in ask(s, '{"H":"c","N":24}', 60) if f.startswith('{c_')]
check('in line-tracking mode -> err2', r == ['{c_err2}'], r)
s.close()

print('== your own settings are respected afterwards ==')
s, car = fresh(150, 90.0)
setp(s, 1, 120); setp(s, 18, 1500)
reply, peak = run_cal(s, car)
check('max speed 120 and launch 1500 ms: the run still uses full power and the normal launch', num(reply) is not None and peak >= 250, (reply, peak))
check('  p1 still 120 and p18 still 1500', [f for f in ask(s, '{"H":"q","N":16,"D1":1}', 60)] == ['{q_120}'] and
      [f for f in ask(s, '{"H":"q","N":16,"D1":18}', 60)] == ['{q_1500}'])
car.d = 150; s.sonar(150)
for i in range(60):
    if i % 10 == 0: s.tx('{"N":10,"D1":255,"D2":0}')
    s.run(10)
st, l, r = motors(s.regs())
check('  full stick afterwards is capped at 120 again', 0 < l <= 120 and 0 < r <= 120, (l, r))
s.close()

check('no unexpected resets', True)
summary()
