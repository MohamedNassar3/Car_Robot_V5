from bench import *
# v2.1 — gyro turns (N13) on a car WITH rotational inertia and a motor deadband (the plant in t5 has none).
# Compares the v2.0 controller (linear taper) with v2.1 (√ taper + braking anticipation from the measured rate + rotation ramp).
OLD = os.environ.get('OLD_ELF')          # اختياري: ELF للإصدار 2.0 للمقارنة ؛ بدونه تُفحص قيم هذا الإصدار وحده

class SpinPlant(Plant):
    def __init__(self, s, k=1.0, tau=0.10, dead=40):
        Plant.__init__(self, s, k); self.tau, self.dead, self.rate = tau, dead, 0.0
    def eff(self, p):
        a = abs(p)
        return 0.0 if a <= self.dead else (1 if p > 0 else -1) * (a - self.dead) * 255.0 / (255 - self.dead)
    def step(self, ms=10):
        st, l, r = motors(self.s.regs())
        tgt = self.k * (self.eff(l) - self.eff(r)) if st else 0.0
        self.rate += (tgt - self.rate) * min(1.0, ms / 1000.0 / self.tau)
        self.s.gyro(int(round(-self.rate * 32)))
        self.s.run(ms)
        self.true_yaw += self.rate * ms / 1000.0
        return self.rate

def turn(elf, ang):
    s = Sim(elf); s.run(1500); s.sonar(200); s.run(300)
    ask(s, '{"N":20,"D1":1}', 40); p = SpinPlant(s)
    t0 = s.t_us; s.tx('{"H":"u","N":13,"D1":%d,"D2":0,"T":8000}' % ang)
    over, done = 0.0, None
    for i in range(900):
        p.step(10)
        over = max(over, (p.true_yaw - ang) * (1 if ang > 0 else -1))
        fr = [f for _, f in s.frames(since_us=t0)]
        if '{u_ok}' in fr or any(f.startswith('{u_err') for f in fr):
            done = (s.t_us - t0) / 1e6; break
    for _ in range(40):
        p.step(10); over = max(over, (p.true_yaw - ang) * (1 if ang > 0 else -1))
    fr = [f for _, f in s.frames(since_us=t0)]
    s.close()
    return p.true_yaw - ang, max(0.0, over), done, '{u_ok}' in fr

print('== N13 turns with inertia (tau 0.1 s) and deadband 40 ==')
print('      angle |  v2.0: error  overshoot  time  |  v2.1: error  overshoot  time')
res = {}
for ang in (90, -90, 180, 45, -30):
    o = turn(OLD, ang) if OLD else (0.0, 0.0, None, False); n = turn(ELF, ang); res[ang] = (o, n)
    print('      %5d | %8.1f° %8.1f° %6.2fs | %8.1f° %8.1f° %6.2fs' % (ang, o[0], o[1], o[2] or -1, n[0], n[1], n[2] or -1))
for ang, (o, n) in res.items():
    check('v2.1 turn %d°: replies ok, final error ≤ 6°' % ang, n[3] and abs(n[0]) <= 6, round(n[0], 1))
    check('v2.1 turn %d°: overshoot ≤ 8°' % ang, n[1] <= 8, round(n[1], 1))
avg_old = sum(abs(o[0]) for o, n in res.values()) / len(res); avg_new = sum(abs(n[0]) for o, n in res.values()) / len(res)
if OLD:
    print('      mean |error|: v2.0 %.1f° , v2.1 %.1f°' % (avg_old, avg_new))
    check('v2.1 is at least as accurate on average as v2.0 (+0.5° slack)', avg_new <= avg_old + 0.5, (round(avg_old, 1), round(avg_new, 1)))
else:
    print('      mean |error| %.1f°  (comparison with v2.0 skipped: set OLD_ELF to run it)' % avg_new)
summary()
