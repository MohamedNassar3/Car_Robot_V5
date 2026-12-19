from bench import *
# v2.2 — settings kept in EEPROM: two alternating copies (A/B) with sequence number + CRC16, written byte by byte
# without blocking the loop, 2 s after the last change. Guard (2) and telemetry rate (5) are session-only.
SLOT = (32, 96); HDR = 4; BODY = 24; TOTAL = HDR + BODY + 2

def crc16(data):
    c = 0xFFFF
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c

def slot(s, i):
    b = s.ee_get(SLOT[i], TOTAL)
    ok = b[0] == ord('N') and b[1] == 1 and b[2] == BODY and crc16(b[:HDR + BODY]) == (b[HDR + BODY] | b[HDR + BODY + 1] << 8)
    return ok, b[3], b[HDR:HDR + BODY]

def image(seq, body, layout=1):
    head = bytes([ord('N'), layout, BODY, seq])
    c = crc16(head + body)
    return head + body + bytes([c & 0xFF, c >> 8])

def getp(s, pid):
    # 200 ms: with telemetry on, a reply can wait behind a 100-byte status frame (9600 baud)
    r = [f for f in ask(s, '{"H":"g","N":16,"D1":%d}' % pid, 200) if f.startswith('{g_')]
    return int(r[-1][3:-1]) if r and r[-1][3:-1].lstrip('-').isdigit() else None

def reboot(s):
    s.reset(); s.run(1500)

DEFAULTS = {1: 255, 2: 1, 3: 15, 4: 40, 5: 0, 6: 1, 7: 50, 8: 250, 9: 500, 10: 25, 11: 130, 12: 100, 13: 1, 15: 1, 16: 60,
            17: 12, 18: 350, 19: 200, 20: 200}
s = boot()
s.sonar(200); s.run(200)
print('== fresh board: blank EEPROM -> defaults ==')
check('EEPROM blank at first boot', s.ee_get(32, 100) == b'\xff' * 100)
vals = {k: getp(s, k) for k in DEFAULTS}
check('all 19 parameters at their defaults', vals == DEFAULTS, {k: v for k, v in vals.items() if v != DEFAULTS[k]})

print('== a change is saved ~2 s later, in the background ==')
changes = {9: 800, 16: 85, 17: 20, 1: 200, 15: 0, 3: 20, 4: 60, 18: 500, 8: 300}
for k, v in changes.items():
    check('set p%d = %d' % (k, v), setp(s, k, v) == v)
check('session-only: guard off (p2=0) and telemetry 5 Hz (p5=5) accepted', setp(s, 2, 0) == 0 and setp(s, 5, 5) == 5)
s.run(1000)
check('nothing written yet 1 s after the last change (debounce)', s.ee_get(32, 100) == b'\xff' * 100)
s.run(1500)
ok0, seq0, body0 = slot(s, 0)
check('copy A written: magic, layout 1, size 24, valid CRC', ok0, s.ee_get(32, TOTAL).hex())
check('copy A sequence 1', seq0 == 1, seq0)
check('copy B still blank', s.ee_get(96, TOTAL) == b'\xff' * TOTAL)
check('stored guard = on and telemetry = 0 (session settings never stored as changed)', body0[1] == 1 and body0[4] == 0, (body0[1], body0[4]))
check('stored deadman 800 (little endian at offset 9)', body0[9] | body0[10] << 8 == 800)

print('== power cycle: settings come back, session settings return to their boot values ==')
t0 = s.t_us; reboot(s)
fr = [f for _, f in s.frames(since_us=t0)]
check('boot is silent again (telemetry rate not restored)', fr == [], fr[:3])
vals = {k: getp(s, k) for k in DEFAULTS}
exp = dict(DEFAULTS); exp.update(changes)
check('all changed parameters restored', vals == exp, {k: (v, exp[k]) for k, v in vals.items() if v != exp[k]})
st_, l_, r_ = motors(s.regs())
t = tele_now(s)
check('after power-up: standby and wheels still', t.get('m') == 0 and l_ == 0 and r_ == 0, (t.get('m'), l_, r_))
check('guard on after power-up (flag 128) and fixed-mode limits from p3/p4 (20/60)', (t.get('f', 0) & 128) and t.get('g') == 20 and t.get('h') == 60, (t.get('f'), t.get('g'), t.get('h')))

print('== the next save goes to the other copy ==')
check('set p9 = 900', setp(s, 9, 900) == 900)
s.run(2500)
ok1, seq1, body1 = slot(s, 1)
ok0b, seq0b, body0b = slot(s, 0)
check('copy B written with sequence 2', ok1 and seq1 == 2, (ok1, seq1))
check('copy A untouched (sequence 1, deadman 800)', ok0b and seq0b == 1 and (body0b[9] | body0b[10] << 8) == 800)
reboot(s)
check('after power cycle: newest copy wins (p9 = 900)', getp(s, 9) == 900)

print('== same value again = no EEPROM write ==')
before = s.ee_get(32, 100)
check('set p9 = 900 again', setp(s, 9, 900) == 900)
s.run(2500)
check('EEPROM unchanged', s.ee_get(32, 100) == before)

print('== slider drag: many values, one save ==')
for v in range(1000, 2100, 100):
    setp(s, 9, v); s.run(150)
s.run(2600)
ok0, seq0, body0 = slot(s, 0); ok1, seq1, body1 = slot(s, 1)
newest = max(((seq0, 0, body0), (seq1, 1, body1)), key=lambda x: x[0])
check('exactly one more copy (sequence 3) holding the last value 2000', ok0 and ok1 and newest[0] == 3 and (newest[2][9] | newest[2][10] << 8) == 2000,
      (seq0, seq1, newest[2][9] | newest[2][10] << 8))

print('== saving never stalls the loop ==')
setp(s, 5, 10); s.run(300)
t0 = s.t_us
setp(s, 16, 100); setp(s, 17, 25); setp(s, 18, 600)
s.run(4000)
ts = [t_ for t_, f in s.frames(since_us=t0) if f.startswith('{"m"')]
gaps = [(b - a) / 1000 for a, b in zip(ts, ts[1:])]
check('10 Hz telemetry stays regular while the copy is written (gaps 85..115 ms)', len(gaps) > 30 and all(85 <= g <= 115 for g in gaps), (min(gaps), max(gaps)))
setp(s, 5, 0); s.run(200)
ok0, seq0, _ = slot(s, 0); ok1, seq1, _ = slot(s, 1)
check('both copies valid, sequences 4 and 3', ok0 and ok1 and sorted((seq0, seq1)) == [3, 4], (ok0, ok1, seq0, seq1))

print('== damaged newest copy -> the previous one is used ==')
ok0, seq0, _ = slot(s, 0); ok1, seq1, _ = slot(s, 1)
new_i = 0 if seq0 > seq1 else 1
raw = bytearray(s.ee_get(SLOT[new_i], TOTAL)); raw[HDR + 9] ^= 0x55; s.ee_set(SLOT[new_i], raw)
reboot(s)
check('falls back to the older copy (p9 = 2000, p16 = 85)', getp(s, 9) == 2000 and getp(s, 16) == 85, (getp(s, 9), getp(s, 16)))
raw = bytearray(s.ee_get(SLOT[1 - new_i], TOTAL)); raw[HDR + 16] ^= 0x01; s.ee_set(SLOT[1 - new_i], raw)
reboot(s)
check('both damaged -> defaults (p9 = 500, p16 = 60)', getp(s, 9) == 500 and getp(s, 16) == 60, (getp(s, 9), getp(s, 16)))

print('== stored values are range-checked; other layouts are ignored ==')
body = bytearray(bytes.fromhex('ff010f28000132fa00200319826401013c0c5e01c800c800'))   # a real v2.2 copy (defaults + p9=800)
assert len(body) == BODY
body[16] = 5                                  # p16 below its minimum (20)
body[9], body[10] = 0x60, 0xEA                # p9 = 60000 > 5000
body[3] = 16                                  # p4 = 16 < p3 + 5
s.ee_set(32, image(7, bytes(body))); s.ee_set(96, b'\xff' * TOTAL)
reboot(s)
check('out-of-range values clamped: p16 = 20, p9 = 5000, p4 = p3 + 5 = 20', (getp(s, 16), getp(s, 9), getp(s, 4)) == (20, 5000, 20),
      (getp(s, 16), getp(s, 9), getp(s, 4)))
s.ee_set(32, image(8, bytes(body), layout=2))
reboot(s)
check('a copy with another layout number is ignored -> defaults', getp(s, 16) == 60 and getp(s, 9) == 500)
check('param 14 reserved after load too', getp(s, 14) is None)

print('== restore defaults (N16 D1=0 D2=1) ==')
for k, v in changes.items(): setp(s, k, v)
setp(s, 5, 4)
s.run(2600)
check('a valid copy exists before the reset', slot(s, 0)[0] or slot(s, 1)[0])
# (telemetry runs at 4 Hz here: a reply may wait behind a 100-byte status frame on the 9600-baud link)
r = [f for f in ask(s, '{"H":"z","N":16,"D1":0}', 250) if f.startswith('{z')];        check('D1=0 without D2=1 is still a bad parameter id (err1)', r == ['{z_err1}'], r)
r = [f for f in ask(s, '{"H":"y","N":16,"D1":0,"D2":2}', 250) if f.startswith('{y')]; check('D1=0 D2=2 -> err1', r == ['{y_err1}'], r)
r = [f for f in ask(s, '{"H":"x","N":16,"D1":0,"D2":1}', 250) if f.startswith('{x')]
check('reset -> {x_ok}', r == ['{x_ok}'], r)
vals = {k: getp(s, k) for k in DEFAULTS}
exp = dict(DEFAULTS); exp[5] = 4
check('all parameters back to defaults (telemetry rate kept for the connected app)', vals == exp, {k: (v, exp[k]) for k, v in vals.items() if v != exp[k]})
check('both copies erased (magic bytes 0xFF)', s.ee_get(32, 1) == b'\xff' and s.ee_get(96, 1) == b'\xff')
s.run(2600)
check('no copy rewritten after the reset', not slot(s, 0)[0] and not slot(s, 1)[0])
reboot(s)
check('power cycle after reset -> defaults', getp(s, 9) == 500 and getp(s, 16) == 60 and getp(s, 1) == 255)
check('set p9 = 700 after reset -> saved again (copy A, sequence 1)', setp(s, 9, 700) == 700)
s.run(2600)
ok0, seq0, _ = slot(s, 0)
check('copy A valid with sequence 1', ok0 and seq0 == 1, (ok0, seq0))

check('no unexpected resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
rg = s.regs(); print('      stack: deepest', 0x8FF - rg['minsp'], 'bytes')
s.close(); summary()
