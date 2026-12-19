from bench import *
s = Sim(ELF, watch=['D4', 'B2'])      # WS2812 data (D4) and pan servo (D10 = PB2)
s.run(1500); s.sonar(80); s.run(300)

print('== WS2812 LED through FastLED (bit timing on D4) ==')
n0 = len(s.pins)
r = ask(s, '{"H":"l","N":17,"D1":255,"D2":0,"D3":0}', 60); check('N17 red -> {l_ok}', '{l_ok}' in r, r)
s.run(100)
ev = [(t, lv) for t, pin, lv in s.pins[n0:] if pin == 'D4']
# decode: groups of rising->falling pairs (high time) ; frame = 24 bits
bits = []
for i in range(len(ev) - 1):
    if ev[i][1] == 1 and ev[i + 1][1] == 0:
        hi = ev[i + 1][0] - ev[i][0]; bits.append(hi)
# take the last 24 bits (the final show)
frame = bits[-24:]
hs = [h for h in frame]
print('      last frame: %d bits; high-times (ns): 0-bits %s ; 1-bits %s' % (len(frame), sorted({h for h in hs if h < 600}), sorted({h for h in hs if h >= 600})))
val = 0
for h in frame: val = (val << 1) | (1 if h >= 600 else 0)
check('24 bits sent', len(frame) == 24, len(frame))
g, rr, b = (val >> 16) & 255, (val >> 8) & 255, val & 255
print('      decoded GRB = (%d,%d,%d)' % (g, rr, b))
check('colour is red (G=0, R>0, B=0) — GRB order', g == 0 and rr > 0 and b == 0, (g, rr, b))
check("'0' bit high-time 250..550 ns (WS2812 spec 350±150)", all(250 <= h <= 550 for h in hs if h < 600), sorted(set(hs)))
check("'1' bit high-time 650..950 ns (spec 700±150)", all(650 <= h <= 950 for h in hs if h >= 600), sorted(set(hs)))
ask(s, '{"H":"l","N":17,"D1":-1}', 60)

print('== servo / head ==')
def servo_angle(since):
    ev = [(t, lv) for t, pin, lv in s.pins if pin == 'B2' and t >= since]
    w = [ev[i + 1][0] - ev[i][0] for i in range(len(ev) - 1) if ev[i][1] == 1 and ev[i + 1][1] == 0]
    return [round((x / 1000 - 544) / (2400 - 544) * 180) for x in w]
t0 = s.t_us * 1000
r = ask(s, '{"H":"h","N":15,"D1":30}', 60); check('N15 head pan 30 -> {h_ok}', '{h_ok}' in r, r)
s.run(900); a = servo_angle(s.t_us * 1000 - 200_000_000)
print('      pan pulses (last 200 ms) -> angles', a[-5:])
check('pan servo pulse ≈ 30°', len(a) > 0 and all(abs(x - 30) <= 3 for x in a[-3:]), a[-5:])
t = tele_now(s); check('telemetry p = 30', t.get('p') == 30, t.get('p'))
ask(s, '{"H":"h","N":15,"D1":90}', 60); s.run(900)

print('== radar scan (N14) ==')
s.sonar(80); s.run(300)
t0 = s.t_us
s.tx('{"H":"s","N":14,"D1":30,"D2":150,"D3":20}')
s.run(7000)
fr = [f for _, f in s.frames(since_us=t0)]
pts = [json.loads(f) for f in fr if f.startswith('{"A"')]
print('      %d scan points: %s' % (len(pts), [(p['A'], p['C']) for p in pts]))
check('scan returned points + {s_ok}', len(pts) >= 5 and '{s_ok}' in fr, (len(pts), fr[-1:]))
check('angles 30..150 step 20', [p['A'] for p in pts] == list(range(30, 151, 20)), [p['A'] for p in pts])
check('distances ≈ 80 cm', all(70 <= p['C'] <= 90 for p in pts), [p['C'] for p in pts])
check('head returns to centre after the scan', tele_now(s).get('p') == 90, tele_now(s).get('p'))
r = ask(s, '{"H":"s","N":14,"D1":10,"D2":170,"D3":10}', 60)
r2 = ask(s, '{"H":"s2","N":14}', 60)
check('second scan while scanning -> err2 (busy)', '{s2_err2}' in r2, r2)
ask(s, '{"N":100}', 60); s.run(500)
check('N100 cancels the scan', not tele_now(s).get('f', 0) & 64, tele_now(s).get('f'))
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
s.close(); summary()
