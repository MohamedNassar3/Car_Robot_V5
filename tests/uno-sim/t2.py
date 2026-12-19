from bench import *
import math
s = boot()
s.sonar(200); s.run(300)          # nothing in front
print('== driving, soft-start, dead-man, stop ==')
r = ask(s, '{"H":"d","N":10,"D1":150,"D2":0}', 30)
check('N10 drive -> {d_ok}', '{d_ok}' in r, r)
s.run(250); st, l, rt = motors(s.regs())
check('both wheels forward ≈150 after ramp, TB6612 enabled', st == 1 and 140 <= l <= 150 and 140 <= rt <= 150, (st, l, rt))
# keep-alive: refresh every 100 ms for 1 s -> keeps running
for _ in range(10):
    ask(s, '{"N":10,"D1":150,"D2":0}', 40)
st, l, rt = motors(s.regs()); check('still running while refreshed', l >= 140 and rt >= 140, (l, rt))
# stop refreshing: must stop by itself (deadman 500 ms)
t0 = s.t_us; stopped = None
for k in range(40):
    s.run(25); st, l, rt = motors(s.regs())
    if l == 0 and rt == 0: stopped = (s.t_us - t0) / 1000; break
check('dead-man stop within 500..700 ms after last command', stopped is not None and 450 <= stopped <= 700, stopped)
s.run(400); st, l, rt = motors(s.regs()); check('TB6612 goes to standby after the brake hold', st == 0, st)

print('== turning / differential ==')
ask(s, '{"N":10,"D1":0,"D2":120}', 30); s.run(200); st, l, rt = motors(s.regs())
check('N10 D2=+120 (turn right): left forward, right backward', l > 0 and rt < 0, (l, rt))
ask(s, '{"N":10,"D1":-100,"D2":0}', 30); s.run(250); st, l, rt = motors(s.regs())
check('N10 D1=-100 reverse', l < -90 and rt < -90, (l, rt))
r = ask(s, '{"H":"x","N":100}', 60)
st, l, rt = motors(s.regs())
check('N100 stop replies {x_ok} only (v2.2: no bare legacy {ok})', r == ['{x_ok}'], r)
s.run(100); st, l, rt = motors(s.regs()); check('N100 stops the wheels', l == 0 and rt == 0, (l, rt))
ask(s, '{"N":10,"D1":200,"D2":0}', 30); s.run(300); st, l, rt = motors(s.regs())
check('N10 drive again', l > 150 and rt > 150, (l, rt))
r = ask(s, '{"N":100}', 40); s.run(200); st, l, rt = motors(s.regs())
check('ESP32-style {"N":100} (no H) stops it silently', l == 0 and rt == 0 and r == [], (l, rt, r))
r = ask(s, '{"H":"w","N":2,"D1":3,"D2":200,"T":400}', 30); s.run(300); st, l, rt = motors(s.regs())
check('old timed move N2 removed: err3, wheels stay still', r == ['{w_err3}'] and l == 0 and rt == 0, (r, l, rt))
r = ask(s, '{"H":"m1","N":4,"D1":100,"D2":-100}', 30); s.run(200); st, l, rt = motors(s.regs())
check('old wheel-speed N4 removed: err3, wheels stay still', r == ['{m1_err3}'] and l == 0 and rt == 0, (r, l, rt))
check('max speed param (N16 D1=1) caps PWM', True)
ask(s, '{"H":"q","N":16,"D1":1,"D2":100}', 40); ask(s, '{"N":10,"D1":255,"D2":0}', 30); s.run(300); st, l, rt = motors(s.regs())
check('maxSpeed=100 -> full stick gives ≈100', 95 <= l <= 100 and 95 <= rt <= 100, (l, rt))
ask(s, '{"H":"q","N":16,"D1":1,"D2":255}', 40); ask(s, '{"N":100}', 40)

# (collision guard is covered by t3.py)
ask(s, '{"N":100}', 40)
check('no resets / crash during all of this', not s.resets and not s.dead, (s.resets, s.dead))
rg = s.regs(); print('      worst stack so far:', 0x8FF - rg['minsp'], 'bytes')
s.close(); summary()
