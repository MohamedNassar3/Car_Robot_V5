from bench import *
import math
# note: every measured time includes ~26 ms for the command frame to cross the 9600-baud link
# v2.1 — acceleration: launch (S-curve + deadband skip), stop on release, rotation ramp, sharp-turn speed reduction.

def fresh():
    s = boot(); s.sonar(200); s.run(300); return s

def keep(s, frame, ms, step=10, every=100):
    """send `frame` every `every` ms (like the app) and sample the wheels every `step` ms -> [(t_ms_from_start, l, r)]"""
    out, t0 = [], s.t_us / 1000.0
    for i in range(int(ms // step)):
        if (i * step) % every == 0: s.tx(frame)
        s.run(step); st, l, r = motors(s.regs()); out.append((s.t_us / 1000.0 - t0, l, r))
    return out

def first_time(samples, cond):
    return next((t for (t, l, r) in samples if cond(l, r)), None)

print('== launch from standstill: deadband skip, S-curve, time to full speed (param 18 = 350 ms) ==')
s = fresh()
smp = keep(s, '{"N":10,"D1":255,"D2":0}', 700)
t_move = first_time(smp, lambda l, r: l > 0)
l_first = next(l for (t, l, r) in smp if l > 0)
t_full = first_time(smp, lambda l, r: l >= 250)
print('      first PWM %d after %s ms ; ≥250 after %s ms' % (l_first, t_move, t_full))
check('starts immediately at the motor deadband (≥ 40 PWM) — no dead time', t_move is not None and t_move <= 40 and l_first >= 40, (t_move, l_first))
check('reaches full speed in ≈ 350 ms (300..420)', t_full is not None and 300 <= t_full <= 420, t_full)
# S-curve: the slope (PWM per 10 ms) right after the start is smaller than later on
sl = [b[1] - a[1] for a, b in zip(smp, smp[1:]) if 0 < a[1] < 250]
early, late = sum(sl[1:4]) / 3.0, max(sl[6:]) if len(sl) > 6 else 0
print('      PWM slope per 10 ms: first steps %s ... later %s' % (sl[:5], sl[6:10]))
check('S-curve: acceleration builds up (early slope < 70 % of the later slope)', late > 0 and early < 0.7 * late, (round(early, 1), late))
check('both wheels equal while launching straight', all(abs(l - r) <= 2 for (t, l, r) in smp), max(abs(l - r) for (t, l, r) in smp))

print('== stop when the stick is released (param 19 = 200 ms) ==')
smp = keep(s, '{"N":10,"D1":0,"D2":0}', 400)
t_zero = first_time(smp, lambda l, r: l == 0 and r == 0)
print('      from 255 to 0 in %s ms ; first samples %s' % (t_zero, [l for (t, l, r) in smp[:6]]))
check('smooth stop: not instant (> 120 ms) and done in ≈ 200 ms (≤ 260)', t_zero is not None and 120 < t_zero <= 260, t_zero)
check('monotonic deceleration', all(b[1] <= a[1] for a, b in zip(smp, smp[1:])), [l for (t, l, r) in smp[:25]])

print('== emergency stop (N100) is instant even at full speed ==')
keep(s, '{"N":10,"D1":255,"D2":0}', 600)
s.tx('{"N":100}'); s.run(12); st, l, r = motors(s.regs())
check('N100: PWM 0 within ~12 ms', l == 0 and r == 0, (l, r))

print('== parameters change the times ==')
check('launch time 800 ms (param 18)', setp(s, 18, 800) == 800)
check('stop time 600 ms (param 19)', setp(s, 19, 600) == 600)
s.run(400)
smp = keep(s, '{"N":10,"D1":255,"D2":0}', 1200); t_full = first_time(smp, lambda l, r: l >= 250)
check('launch with 800 ms setting: ≈ 800 ms (720..900)', t_full is not None and 720 <= t_full <= 900, t_full)
smp = keep(s, '{"N":10,"D1":0,"D2":0}', 900); t_zero = first_time(smp, lambda l, r: l == 0 and r == 0)
check('stop with 600 ms setting: ≈ 600 ms (520..680)', t_zero is not None and 520 <= t_zero <= 680, t_zero)
check('smooth acceleration off (param 6 = 0)', setp(s, 6, 0) == 0)
smp = keep(s, '{"N":10,"D1":255,"D2":0}', 100); t_full = first_time(smp, lambda l, r: l >= 250)
check('ramp off: full speed at once (≤ 40 ms incl. the frame transfer)', t_full is not None and t_full <= 40, t_full)
smp = keep(s, '{"N":10,"D1":0,"D2":0}', 100); t_zero = first_time(smp, lambda l, r: l == 0)
check('ramp off: stops at once (≤ 40 ms incl. the frame transfer)', t_zero is not None and t_zero <= 40, t_zero)
for pid, val in ((6, 1), (18, 350), (19, 200)): setp(s, pid, val)
ask(s, '{"N":100}', 40); s.close()

print('== rotation: separate turn acceleration (param 20 = 200 ms), symmetric wheels ==')
s = fresh()
smp = keep(s, '{"N":10,"D1":0,"D2":200}', 400)
t_rot = first_time(smp, lambda l, r: l >= 198)
print('      pivot right: ±200 after %s ms ; samples %s' % (t_rot, [(l, r) for (t, l, r) in smp[:8]]))
check('pivot: wheels mirror each other (L = −R) throughout', all(abs(l + r) <= 2 for (t, l, r) in smp), max(abs(l + r) for (t, l, r) in smp))
check('pivot reaches ±200 in ≈ 200·200/255 ≈ 155 ms (110..210), not instantly', t_rot is not None and 110 <= t_rot <= 210, t_rot)
smp = keep(s, '{"N":10,"D1":0,"D2":0}', 300)
t_end = first_time(smp, lambda l, r: l == 0 and r == 0)
check('turn release ends the rotation twice as fast (≤ 110 ms)', t_end is not None and t_end <= 110, t_end)

print('== entering a bend while driving: speed stays, only the rotation ramps ==')
keep(s, '{"N":10,"D1":150,"D2":0}', 800)
smp = keep(s, '{"N":10,"D1":150,"D2":60}', 300)
mids = [(l + r) / 2.0 for (t, l, r) in smp]
diffs = [l - r for (t, l, r) in smp]
print('      (L+R)/2 during the bend entry: %s ; L−R: %s' % ([round(m) for m in mids[:8]], diffs[:8]))
check('forward component unchanged (≈150) while turning in', all(abs(m - 150) <= 3 for m in mids), (min(mids), max(mids)))
check('rotation builds up gradually (L−R grows over ≥ 3 steps to 120)', diffs[0] < 100 and diffs[-1] >= 118, (diffs[0], diffs[-1]))
ask(s, '{"N":100}', 40); s.run(300)

print('== sharp turn at speed: both wheels slowed by the same factor (radius kept) ==')
def steady(thr, steer):
    smp = keep(s, '{"N":10,"D1":%d,"D2":%d}' % (thr, steer), 900)
    ask(s, '{"N":100}', 40); s.run(300)
    return smp[-1][1], smp[-1][2]
l, r = steady(255, 100)
k = math.sqrt(9000 / ((255 + 111) / 2 * (255 - 111) / 2))
print('      stick 255/100 -> wheels (%d, %d)  [unlimited mix would be (255, 111)]' % (l, r))
check('fast sharp arc is slowed: ≈ (255·k, 111·k) with k = √(9000 / (V·W)) ≈ %.2f' % k, abs(l - 255 * k) <= 6 and abs(r - 111 * k) <= 6, (l, r))
check('...and the curve shape (L/R ratio) is kept', abs(l / max(r, 1) - 255 / 111.0) < 0.15, round(l / max(r, 1), 2))
l, r = steady(150, 40)
check('gentle arc (V·W below the limit) untouched: (190, 110)', abs(l - 190) <= 3 and abs(r - 110) <= 3, (l, r))
l, r = steady(0, 255)
check('pivot in place untouched: (255, −255)', l >= 250 and r <= -250, (l, r))
l, r = steady(255, 0)
check('straight full speed untouched', l >= 250 and r >= 250, (l, r))
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
s.close(); summary()
