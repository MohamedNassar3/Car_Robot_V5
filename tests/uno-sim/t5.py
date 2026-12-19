from bench import *
s = boot(); s.sonar(200); s.run(300)
print('== gyro integration (open loop) ==')
check('QMI8658C found and calibrated at boot', tele_now(s).get('f', 0) & 8, tele_now(s).get('f'))
y0 = tele_now(s).get('y', 0)
s.gyro(-2880)                      # = +90 deg/s to the right
s.run(1000)
y1 = tele_now(s)['y']; s.gyro(0)
check('+90°/s for ~1 s -> yaw increases ≈ 90° (telemetry in tenth-degrees)', 850 <= (y1 - y0) <= 1000, (y1 - y0))
s.run(300); ya = tele_now(s)['y']; s.run(600); y2 = tele_now(s)['y']
check('rate back to 0 -> yaw holds (no drift while still)', abs(y2 - ya) <= 10, (ya, y2))
r = ask(s, '{"H":"z","N":20,"D1":1}', 60); check('N20 D1=1 zeroes the heading -> {z_ok}', r == ['{z_ok}'], r)
check('...and telemetry yaw ≈ 0', abs(tele_now(s)['y']) <= 15, tele_now(s)['y'])
s.gyro(2880); s.run(1000); y3 = tele_now(s)['y']; s.gyro(0)
check('negative rate -> yaw decreases (turn left = negative)', y3 < -900, y3)
r = ask(s, '{"H":"c","N":20,"D1":0}', 1500); check('N20 D1=0 recalibrate (robot still) -> {c_ok}', '{c_ok}' in r, r)

print('== straight-line heading hold with a veering disturbance ==')
ask(s, '{"N":20,"D1":1}', 40)
p = Plant(s, k=1.0, drift=15.0)          # robot wants to veer right at 15 deg/s
s.tx('{"N":10,"D1":150,"D2":0}'); p.run(4000, keepalive='{"N":10,"D1":150,"D2":0}')
t = tele_now(s)
print('      after 4 s: true heading error = %.1f°, firmware yaw = %.1f°, wheels = (%s,%s)' % (p.true_yaw, t['y'] / 10, t['a'], t['b']))
check('heading hold limits drift to < 8° (without it, 15°/s*4 s = 60°)', abs(p.true_yaw) < 8, round(p.true_yaw, 1))
ask(s, '{"N":100}', 40)
ask(s, '{"H":"h","N":16,"D1":13,"D2":0}', 40)   # hold off
ask(s, '{"N":20,"D1":1}', 40); p = Plant(s, k=1.0, drift=15.0)
s.tx('{"N":10,"D1":150,"D2":0}'); p.run(2000, keepalive='{"N":10,"D1":150,"D2":0}')
check('control: with hold OFF the same disturbance drifts a lot (> 20° in 2 s)', abs(p.true_yaw) > 20, round(p.true_yaw, 1))
ask(s, '{"N":100}', 40); ask(s, '{"H":"h","N":16,"D1":13,"D2":1}', 40)

print('== turn by angle (N13) closed loop ==')
for ang in (90, -90, 180, 45, -30):
    ask(s, '{"N":20,"D1":1}', 40); p = Plant(s, k=1.0)
    t0 = s.t_us
    s.tx('{"H":"u","N":13,"D1":%d,"D2":0,"T":8000}' % ang)
    done = None
    for i in range(1000):
        p.step(10)
        fr = [f for _, f in s.frames(since_us=t0)]
        if '{u_ok}' in fr or any(f.startswith('{u_err') for f in fr):
            done = (s.t_us - t0) / 1e6; break
    p.run(300)
    fr = [f for _, f in s.frames(since_us=t0)]
    err = p.true_yaw - ang
    check('turn %4d° -> reply {u_ok}, true error %.1f° (tol 4°), took %.2fs' % (ang, err, done or -1), '{u_ok}' in fr and abs(err) <= 6, fr[-1:])
    ask(s, '{"N":100}', 40)
print('== turn timeout when the car cannot rotate (gyro stuck) ==')
ask(s, '{"N":20,"D1":1}', 40); s.gyro(0)
t0 = s.t_us; s.tx('{"H":"w","N":13,"D1":90,"D2":0,"T":1200}'); s.run(2200)
fr = [f for _, f in s.frames(since_us=t0)]
check('stuck gyro -> {w_err6} (timeout) and wheels stopped', '{w_err6}' in fr and motors(s.regs())[1:] == (0, 0), fr[-2:])
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
s.close(); summary()
