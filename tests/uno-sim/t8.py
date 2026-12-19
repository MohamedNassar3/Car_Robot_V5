from bench import *
# v2.1 — dynamic collision guard with a MOVING car (Car plant: deadband 40, top speed 60 cm/s, inertia, short brake).
# The car is driven straight at a wall by refreshing N10 every 100 ms, exactly like the app.

def approach(thr, start=150, vmax=60.0, ms=7000, params=()):
    s = boot()
    for pid, val in params: setp(s, pid, val)
    car = Car(s, start, vmax=vmax)
    car.step(10); s.run(400)                       # first echoes, head settled
    car.drive(ms, thr)
    # first moment the firmware cut the PWM below the cruise value it had reached (guard engaged)
    want = min(255, thr); peak = 0; brake_at = None
    for (t, d, v, l, r) in car.log:
        peak = max(peak, l)
        if peak >= want - 6 and l < peak - 6:
            brake_at = d; break
    vmax_seen = max(v for (t, d, v, l, r) in car.log)
    t = tele_now(s)
    end = car.log[-1]
    s.close()
    return dict(brake_at=brake_at, final=end[1], v_end=end[2], min_d=car.min_d, vmax=vmax_seen, tele=t)

print('== approach a wall at full speed vs slowly (dynamic mode, defaults) ==')
fast = approach(255)
slow = approach(110, ms=11000)
for name, r in (('fast (stick 255)', fast), ('slow (stick 110)', slow)):
    print('      %-17s top %.0f cm/s | guard starts slowing at %s cm | stops at %.1f cm (closest %.1f) | end speed %.1f | flags %s'
          % (name, r['vmax'], None if r['brake_at'] is None else round(r['brake_at'], 1), r['final'], r['min_d'], r['v_end'], r['tele'].get('f')))
check('fast: stops (no creeping into the wall)', abs(fast['v_end']) < 0.5, fast['v_end'])
check('fast: never closer than the minimum gap − 3 cm (15 − 3)', fast['min_d'] >= 12, round(fast['min_d'], 1))
check('fast: ends near the minimum gap (≤ 15 + 4 cm)', fast['final'] <= 19, round(fast['final'], 1))
check('slow: stops near the minimum gap too (12..19 cm)', 12 <= slow['min_d'] and slow['final'] <= 19 and abs(slow['v_end']) < 0.5, (round(slow['min_d'], 1), round(slow['final'], 1)))
check('dynamic: the fast car starts braking much earlier than the slow one (≥ 10 cm earlier)',
      fast['brake_at'] and slow['brake_at'] and fast['brake_at'] >= slow['brake_at'] + 10, (fast['brake_at'], slow['brake_at']))
check('fast car starts braking ≥ 30 cm out (≈ 15 + 0.15·v + v²/2a at ~55 cm/s)', fast['brake_at'] and fast['brake_at'] >= 30, fast['brake_at'])
check('slow car is allowed much closer before slowing (≤ 22 cm)', slow['brake_at'] and slow['brake_at'] <= 22, slow['brake_at'])
check('stopped at the wall: flag 4 (guard blocking) set', bool(fast['tele'].get('f', 0) & 4), fast['tele'].get('f'))

print('== fixed mode (param 15 = 0) for comparison: starts slowing at the fixed 40 cm ==')
fixed = approach(255, params=[(15, 0)])
print('      fixed mode        guard starts slowing at %s cm | stops at %.1f cm (closest %.1f)' % (None if fixed['brake_at'] is None else round(fixed['brake_at'], 1), fixed['final'], fixed['min_d']))
check('fixed mode starts slowing at the fixed 40 cm (seen at 33..41 cm: sonar period + median filter ≈ 90 ms ≈ 5 cm at 60 cm/s)',
      fixed['brake_at'] and 33 <= fixed['brake_at'] <= 41, fixed['brake_at'])
check('fixed mode also stops without touching (closest ≥ 12 cm)', fixed['min_d'] >= 12, round(fixed['min_d'], 1))

print('== telemetry g/h follow the real-time speed ==')
s = boot(); car = Car(s, 250); car.step(10); s.run(400)
g_h = []
for thr in (0, 120, 180, 255):
    car.d = 250.0                                  # keep the wall far away
    car.drive(1200, thr) if thr else car.drive(300, 0)
    t = tele_now(s); g_h.append((thr, round(car.v, 1), t.get('g'), t.get('h')))
for row in g_h: print('      stick %3d  true speed %5.1f cm/s  ->  g (danger) %s cm , h (slow-down) %s cm' % row)
check('at rest: g = 15 (minimum gap), h = g + 5', g_h[0][2] == 15 and g_h[0][3] == 20, g_h[0])
check('g and h grow with speed (monotonic)', all(a[2] < b[2] and a[3] < b[3] for a, b in zip(g_h, g_h[1:])), g_h)
v = g_h[-1][1]
gexp, hexp = 15 + 0.15 * v + v * v / 700, 15 + 0.15 * v + v * v / 300
check('at full speed g ≈ 15 + 0.15·v + v²/700 = %.0f , h ≈ 15 + 0.15·v + v²/300 = %.0f (±4)' % (gexp, hexp),
      abs(g_h[-1][2] - gexp) <= 4 and abs(g_h[-1][3] - hexp) <= 4, g_h[-1])
ask(s, '{"N":100}', 40); s.close()

print('== obstacle appears suddenly in front of the fast car -> instant brake ==')
s = boot(); car = Car(s, 300); car.step(10); s.run(400)
car.drive(1500, 255)                               # cruise at full speed, nothing ahead
v0 = car.v
car.d = 26.0                                       # a box is put 26 cm in front
t_cut = None
for i in range(40):
    if i % 10 == 0: s.tx('{"N":10,"D1":255,"D2":0}')
    car.step(10)
    if t_cut is None and car.log[-1][3] == 0: t_cut = (i + 1) * 10
car.drive(1500, 255)
t = tele_now(s)
print('      speed %.0f cm/s, box at 26 cm -> PWM cut to 0 after %s ms ; closest %.1f cm ; flags %s' % (v0, t_cut, car.min_d, t.get('f')))
check('PWM cut to 0 within 100 ms (next sonar readings)', t_cut is not None and t_cut <= 100, t_cut)
check('no collision: never closer than 8 cm', car.min_d >= 8, round(car.min_d, 1))
check('afterwards the car creeps to the minimum gap and stays blocked (flag 4)', car.log[-1][1] >= 12 and abs(car.log[-1][2]) < 0.5 and bool(t.get('f', 0) & 4), (round(car.log[-1][1], 1), round(car.log[-1][2], 1), t.get('f')))
ask(s, '{"N":100}', 40); s.close()

print('== top-speed setting (param 16) feeds the speed estimate ==')
s = boot(); setp(s, 16, 90); car = Car(s, 300, vmax=90.0); car.step(10); s.run(400)
car.drive(1200, 255); t90 = tele_now(s); ask(s, '{"N":100}', 40); s.close()
print('      top speed set 90 (car really 90): cruising -> g %s cm , h %s cm   (with 60 it was g %s , h %s)' % (t90.get('g'), t90.get('h'), g_h[-1][2], g_h[-1][3]))
check('g at full speed with top 90 ≈ 15 + 0.15·90 + 90²/700 = 40 (±5)', abs(t90.get('g', 0) - 40) <= 5, t90.get('g'))
faster = approach(255, vmax=90.0, params=[(16, 90)])
print('      top 90 cm/s       guard starts slowing at %s cm | stops at %.1f cm (closest %.1f)' % (None if faster['brake_at'] is None else round(faster['brake_at'], 1), faster['final'], faster['min_d']))
check('a 90 cm/s car (setting 90) stops safely: closest ≥ 12 cm', faster['min_d'] >= 12 and abs(faster['v_end']) < 0.5, round(faster['min_d'], 1))
print('== a car faster than its setting (real 90 cm/s, setting left at 60) ==')
wrong = approach(255, vmax=90.0)
print('      real 90, set 60   guard starts slowing at %s cm | stops at %.1f cm (closest %.1f)' % (None if wrong['brake_at'] is None else round(wrong['brake_at'], 1), wrong['final'], wrong['min_d']))
check('mis-set top speed: still no collision (closest ≥ 8 cm) thanks to the reaction margin and the hard-brake line', wrong['min_d'] >= 8, round(wrong['min_d'], 1))
summary()
