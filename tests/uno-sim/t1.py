from bench import *
s = boot()
print('== link / protocol basics ==')
check('boots without reset', not s.resets and not s.dead)
check('silent at boot (telemetry off by default)', s.frames() == [], s.frames())
check('{Heartbeat} ignored silently', ask(s, '{Heartbeat}') == [])
check('{WA_OK} / {Factory} from ESP32 ignored', ask(s, '{WA_OK}{Factory}') == [])
r = ask(s, '{"H":"p1","N":12,"D1":0}');           check('ping -> {p1_pong}', r == ['{p1_pong}'], r)
r = ask(s, '{ "H" : "p2" , "N" : 12 , "D1" : 0 }'); check('frame with a space right after { is not a command (ESP32 strips spaces anyway)', r == [], r)
r = ask(s, '{"N":12,"D1":0}');                      check('ping without H -> bare {pong}', r == ['{pong}'], r)
r = ask(s, '{"H":"i1","N":12}', 120)
check('info frame (v2.2.0, protocol 4)', len(r) == 1 and '"I":"NASSAR_CAR"' in r[0] and '"V":"2.2.0"' in r[0] and '"W":4' in r[0], r)
info = tele(r[0]) if r else {}
check('gyro detected (G=1)', info.get('G') == 1, info)
check('sonar not detected without echo (U=0)', info.get('U') == 0, info)
s.sonar(100); s.run(400)
r = ask(s, '{"H":"i2","N":12}', 120); info = tele(r[0]) if r else {}
check('sonar detected once echoes arrive (U=1)', info.get('U') == 1, info)
r = ask(s, '{"H":"x","N":99}');         check('unknown N -> err3', r == ['{x_err3}'], r)
r = ask(s, '{"H":"a","N":16,"D1":0}');  check('bad param id -> err1', r == ['{a_err1}'], r)
r = ask(s, '{"H":"q","N":16,"D1":9}');  check('read param 9 (deadman) = 500', r == ['{q_500}'], r)
r = ask(s, '{"H":"q","N":16,"D1":9,"D2":800}'); check('write param 9 = 800', r == ['{q_800}'], r)
r = ask(s, '{"H":"q","N":16,"D1":9,"D2":50}');  check('param clamped to 100', r == ['{q_100}'], r)
r = ask(s, '{"H":"q","N":16,"D1":9,"D2":500}'); check('restore 500', r == ['{q_500}'], r)
r = ask(s, '{"H":"q","N":16,"D1":14}'); check('param 14 (old kit-app joystick speed) is reserved -> err1', r == ['{q_err1}'], r)
r = ask(s, '{"H":"q","N":16,"D1":14,"D2":200}'); check('... and cannot be written', r == ['{q_err1}'], r)
print('== v2.2: old kit-app commands removed (answer err3, never move anything) ==')
legacy = ['{"H":"L%d","N":1,"D1":0,"D2":200,"D3":1}', '{"H":"L%d","N":2,"D1":3,"D2":200,"T":500}', '{"H":"L%d","N":3,"D1":3,"D2":200}',
          '{"H":"L%d","N":4,"D1":200,"D2":200}', '{"H":"L%d","N":5,"D1":1,"D2":30}', '{"H":"L%d","N":7,"D1":0,"D2":255,"D3":0,"D4":0,"T":500}',
          '{"H":"L%d","N":8,"D1":0,"D2":255,"D3":0,"D4":0}', '{"H":"L%d","N":21,"D1":2}', '{"H":"L%d","N":22,"D1":1}', '{"H":"L%d","N":23}',
          '{"H":"L%d","N":101,"D1":1}', '{"H":"L%d","N":102,"D1":1}', '{"H":"L%d","N":105,"D1":1}', '{"H":"L%d","N":106,"D1":3}', '{"H":"L%d","N":110}']
bad = []
for i, f in enumerate(legacy):
    r = ask(s, f % i, 60)
    if r != ['{L%d_err3}' % i]: bad.append((f % i, r))
check('all 15 legacy commands -> err3 with their H', not bad, bad)
s.run(400); st, l, r_ = motors(s.regs())
check('none of them moved the wheels', l == 0 and r_ == 0, (l, r_))
r = ask(s, '{"N":102,"D1":1}', 60); check('legacy N102 without H: no reply at all (no bare {ok})', r == [], r)
t = tele_now(s); check('mode still standby (N101 did not switch to line tracking)', t.get('m') == 0, t.get('m'))
check('head still centred (N5/N106 ignored)', 85 <= t.get('p', 0) <= 95, t.get('p'))
check('sonar distance now comes from telemetry: d ≈ 100', 95 <= t.get('d', 0) <= 105, t.get('d'))
print('== telemetry ==')
r = ask(s, '{"H":"t","N":19}', 200);    check('N19 -> one telemetry frame', len(r) == 1 and r[0].startswith('{"m":'), r)
t = tele(r[0]); print('     ', t)
check('battery ≈ 7.4 V', 700 <= t['v'] <= 790, t['v'])
check('flags: gyro+sonar ok (8+16) and guard on (128)', (t['f'] & (8 | 16 | 128)) == (8 | 16 | 128), t['f'])
check('guard limits g/h in telemetry, at rest = minimum gap 15 / 15+5', t.get('g') == 15 and t.get('h') == 20, (t.get('g'), t.get('h')))
check('telemetry frame fits OUT_MAX (112) with g/h', len(r[0]) <= 112, len(r[0]))
t0 = s.t_us
r = ask(s, '{"H":"q","N":16,"D1":5,"D2":10}', 30);  check('enable telemetry 10 Hz -> {q_10}', '{q_10}' in r, r)
s.run(1000)
fr = [f for t_, f in s.frames(since_us=t0) if f.startswith('{"m"')]
check('≈10 telemetry frames per second', 9 <= len(fr) <= 11, len(fr))
ts = [t_ for t_, f in s.frames(since_us=t0) if f.startswith('{"m"')]
gaps = [(b - a) / 1000 for a, b in zip(ts, ts[1:])]
check('telemetry period 100±15 ms', all(85 <= g <= 115 for g in gaps), [round(g) for g in gaps])
check('no resets', not s.resets, s.resets)
rg = s.regs(); print('      stack: min SP', rg['minsp'], '-> deepest', 0x8FF - rg['minsp'], 'bytes; static RAM end 0x%X' % (0x100 + 1124), ' headroom', rg['minsp'] - (0x100 + 1124))
s.close()
summary()
