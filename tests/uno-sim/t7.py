from bench import *
s = boot(); s.sonar(150); s.run(400)

def wheels_log(label, ms, step=100):
    out = []
    for _ in range(int(ms // step)):
        s.run(step); st, l, r = motors(s.regs()); out.append((l, r))
    print('      %-26s %s' % (label, out))
    return out

print('== modes (N11) ==')
r = ask(s, '{"H":"m","N":11,"D1":3}', 80); check('avoid mode -> {m_ok}', '{m_ok}' in r, r)
w = wheels_log('avoid, road clear', 1000); check('avoid: drives forward when clear', w[-1][0] > 50 and w[-1][1] > 50, w[-1])
t = tele_now(s); check('telemetry m=3', t.get('m') == 3, t.get('m'))
s.sonar(12); s.run(300)
w = wheels_log('avoid, obstacle at 12 cm', 2500)
check('avoid: reacts to the obstacle (stops/turns/reverses)', any(not (a > 50 and b > 50) for a, b in w[:12]), w[:6])
s.sonar(150); s.run(1200)
ask(s, '{"H":"m","N":11,"D1":0}', 80); s.run(400); st, l, rt = motors(s.regs())
check('idle mode stops the wheels', l == 0 and rt == 0, (l, rt))

r = ask(s, '{"H":"m","N":11,"D1":4}', 80); check('follow mode -> {m_ok}', '{m_ok}' in r, r)
s.sonar(20); w = wheels_log('follow, target at 20 cm', 1200)
s.sonar(60); w2 = wheels_log('follow, target at 60 cm', 1500)
check('follow: approaches a far target', w2[-1][0] > 30 and w2[-1][1] > 30, w2[-1])
ask(s, '{"N":100}', 80)

r = ask(s, '{"H":"m","N":11,"D1":2}', 80); check('line mode -> {m_ok}', '{m_ok}' in r, r)
# line sensors: A0=right, A1=middle, A2=left ; ADC mV. dark line -> high reading (ITR20001), threshold ~250 counts (≈1.2 V)
def line(l, m, r_):
    s.adc(2, 3000 if l else 0); s.adc(1, 3000 if m else 0); s.adc(0, 3000 if r_ else 0)
line(0, 1, 0); w = wheels_log('line: centred', 600); check('line: centred -> straight ahead', abs(w[-1][0] - w[-1][1]) <= 20 and w[-1][0] > 30, w[-1])
line(1, 0, 0); w = wheels_log('line: line on the left', 600); check('line: left sensor -> steer left (right wheel faster)', w[-1][1] > w[-1][0], w[-1])
line(0, 0, 1); w = wheels_log('line: line on the right', 600); check('line: right sensor -> steer right (left wheel faster)', w[-1][0] > w[-1][1], w[-1])
line(0, 0, 0); w = wheels_log('line: lost the line', 1500)
line(0, 1, 0); ask(s, '{"N":100}', 80)

r = ask(s, '{"H":"m","N":11,"D1":5,"D2":0}', 80); check('dance -> {m_ok}', '{m_ok}' in r, r)
w = wheels_log('dance', 4000, 250)
check('dance moves the wheels', any(a != 0 or b != 0 for a, b in w), w[:4])
ask(s, '{"N":100}', 80); s.run(500)
t = tele_now(s); check('N100 returns to idle (m=0)', t.get('m') == 0, t.get('m'))

print('== robustness ==')
junk = b'\x00\xff{{{"N":}\x07garbage{"N":12,"D1":0'    # incomplete frame then garbage
s.tx(junk); s.run(len(junk) * 1.05 + 40)
r = ask(s, '{"H":"ok1","N":12,"D1":0}', 80); check('recovers after garbage + unterminated frame', '{ok1_pong}' in r, r)
long = '{"H":"x","N":12,"D1":0,' + '"D2":1,' * 30 + '"D3":0}'
r = ask(s, long, 100); check('over-long frame (>100 B) is dropped, no crash', not s.resets and not s.dead, r)
r = ask(s, '{"H":"ok2","N":12,"D1":0}', 80); check('next frame OK after the long one', '{ok2_pong}' in r, r)
t0 = s.t_us
for i in range(15): s.tx('{"H":"f%d","N":12,"D1":0}' % i)
s.run(15 * 28 * 1.05 + 400)
fr = [f for _, f in s.frames(since_us=t0)]
check('15 back-to-back pings: all 15 answered', sum(1 for f in fr if f.endswith('_pong}')) == 15, len(fr))
ask(s, '{"H":"q","N":16,"D1":5,"D2":10}', 80)       # 10 Hz telemetry + a command storm
t0 = s.t_us
for i in range(10): s.tx('{"H":"g%d","N":12,"D1":0}' % i)
s.run(10 * 28 * 1.05 + 600)
fr = [f for _, f in s.frames(since_us=t0)]
pongs = sum(1 for f in fr if f.endswith('_pong}')); tel = sum(1 for f in fr if f.startswith('{"m"'))
print('      under telemetry load: %d/10 pongs answered, %d telemetry frames' % (pongs, tel))
check('replies are never dropped by telemetry (priority queue)', pongs == 10, pongs)
info = tele(ask(s, '{"H":"i","N":12}', 200)[-1] if True else '{}') if False else None
ask(s, '{"H":"q","N":16,"D1":5,"D2":0}', 80); s.run(300)
r = ask(s, '{"H":"i","N":12}', 150); inf = tele(r[0]) if r else {}
print('      info after the storm:', inf)
check('queue-drop counter X is small (<=5)', inf.get('X', 99) <= 5, inf.get('X'))
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
rg = s.regs(); print('      worst stack over everything: %d bytes (free RAM margin %d B)' % (0x8FF - rg['minsp'], rg['minsp'] - (0x100 + 1397)))
s.close(); summary()
