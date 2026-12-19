from bench import *
# v2.1: the guard has two modes — dynamic (default, distance from the real-time speed) and fixed (v2.0 behaviour).
# This file checks both with a static obstacle; t8.py drives a moving car into a wall.
s = boot()

def guard_case(cm, thr=200):
    ask(s, '{"N":100}', 40); s.sonar(cm); s.run(500)
    l, r = hold(s, '{"N":10,"D1":%d,"D2":0}' % thr, 800)
    s.tx('{"N":10,"D1":%d,"D2":0}' % thr); s.run(40)
    return l, r, tele_now(s)

print('== fixed mode (N16 D1=15 D2=0): linear slow zone between 15 and 40 cm, as in v2.0 ==')
check('param 15 -> 0', setp(s, 15, 0) == 0)
for cm, label in [(60, 'free (60 cm)'), (30, 'slow zone (30 cm)'), (10, 'stop zone (10 cm)')]:
    l, r, t = guard_case(cm)
    print('      %-18s wheels L=%d R=%d | d=%s flags=%s g=%s h=%s' % (label, l, r, t.get('d'), t.get('f'), t.get('g'), t.get('h')))
    if cm == 60: check('free road -> full speed 200', l >= 195 and r >= 195, (l, r))
    if cm == 30:
        expect = 70 + (255 - 70) * (30 - 15) // (40 - 15)      # creep PWM + linear ramp = 181
        check('slow zone limits speed (≈ linear 70..255 between 15 and 40 cm)', abs(l - min(200, expect)) <= 6, (l, 'expected ~%d' % min(200, expect)))
        check('fixed mode: telemetry g/h = parameters 3/4 (15/40)', t.get('g') == 15 and t.get('h') == 40, (t.get('g'), t.get('h')))
    if cm == 10:
        check('stop zone blocks forward', l == 0 and r == 0, (l, r))
        check('flag 4 (guard blocking) set in telemetry', bool(t.get('f', 0) & 4), t.get('f'))

print('== dynamic mode (default): the allowed speed follows the stopping envelope ==')
check('param 15 -> 1', setp(s, 15, 1) == 1)
import math
def expect_pwm(d, dmin=15, top=60, brake=12, react=0.15, dead=40):
    a = min(350, max(30, top * top // (2 * brake))); at = int(a * react)
    v = int(math.isqrt(at * at + 2 * a * (d - dmin))) - at
    return max(70, min(255, dead + v * (255 - dead) * 256 // (top * 256)))
for cm, label in [(60, 'far (60 cm)'), (30, '30 cm'), (20, '20 cm'), (10, 'below gap (10 cm)')]:
    l, r, t = guard_case(cm)
    print('      %-18s wheels L=%d R=%d | d=%s flags=%s g=%s h=%s' % (label, l, r, t.get('d'), t.get('f'), t.get('g'), t.get('h')))
    if cm == 60: check('far: full requested speed 200', l >= 195 and r >= 195, (l, r))
    if cm == 30: check('30 cm: envelope allows ~%d ≥ 200 -> not limited (fixed mode would cut to 181)' % expect_pwm(30), l >= 195, (l, r))
    if cm == 20: check('20 cm: limited to the envelope ≈ %d' % expect_pwm(20), abs(l - expect_pwm(20)) <= 8 and abs(r - expect_pwm(20)) <= 8, (l, r))
    if cm == 10:
        check('below the minimum gap: forward blocked', l == 0 and r == 0, (l, r))
        check('flag 4 (guard blocking) set', bool(t.get('f', 0) & 4), t.get('f'))
ask(s, '{"N":10,"D1":-150,"D2":0}', 30); l, r = hold(s, '{"N":10,"D1":-150,"D2":0}', 500)
check('reversing allowed with an obstacle ahead', l < -140 and r < -140, (l, r))
ask(s, '{"N":100}', 40)
ask(s, '{"H":"g","N":16,"D1":2,"D2":0}', 40)
s.sonar(10); s.run(500)
l, r = hold(s, '{"N":10,"D1":200,"D2":0}', 600); check('guard off (N16 D1=2 D2=0): drives into obstacle', l >= 190, (l, r))
ask(s, '{"N":100}', 40); ask(s, '{"H":"g","N":16,"D1":2,"D2":1}', 40)
s.sonar(0)   # sonar lost
s.run(800)
l, r = hold(s, '{"N":10,"D1":200,"D2":0}', 600)
check('sonar lost (no echoes): guard inactive but driving still works', l >= 190, (l, r))
ask(s, '{"N":100}', 40)
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
s.close(); summary()
