from bench import *
# v2.1: the IR remote was removed (IR frames on D9 must do nothing). v2.2: the old kit-app commands were removed
# (N102 joystick answers err3, parameter 14 is reserved). The board key still cycles the modes.
s = boot()
s.sonar(200); s.run(300)
print('== IR remote removed ==')
for code, name in [(16736925, 'up'), (16754775, 'down'), (16720605, 'left'), (16761405, 'right'), (16738455, '1 = line mode')]:
    s.ir(code); s.run(250); st, l, r = motors(s.regs())
    check('NEC "%s" on D9 is ignored (wheels stay 0)' % name, l == 0 and r == 0, (l, r))
s.ir_repeat(); s.run(200); st, l, r = motors(s.regs()); check('NEC repeat frame ignored', l == 0 and r == 0, (l, r))
t = tele_now(s); check('mode unchanged by IR (standby = 0)', t.get('m') == 0, t.get('m'))

print('== v2.2: old kit-app joystick (N102) removed ==')
for d1 in (1, 3, 9):
    r = ask(s, '{"H":"j","N":102,"D1":%d}' % d1, 30); s.run(500); st, l, r_ = motors(s.regs())
    check('N102 D1=%d -> err3 and no movement' % d1, r == ['{j_err3}'] and l == 0 and r_ == 0, (r, l, r_))
check('param 14 reserved (err1)', setp(s, 14, 150) is None)
ask(s, '{"N":100}', 40)

print('== board key (D2) still changes the mode ==')
# simavr re-applies the internal pull-up on every PORTD write (the breathing LED on D4 writes PORTD every 40 ms),
# which would mask a simulated key press; a solid manual colour (N17) keeps PORTD quiet during the press.
modes_seen = []
for _ in range(2):
    ask(s, '{"N":100}', 40); ask(s, '{"N":17,"D1":255,"D2":255,"D3":255}', 40); s.run(200)
    s.pin('D2', 1); s.run(50); s.pin('D2', 0); s.run(150); s.pin('D2', 1); s.run(400)
    modes_seen.append(tele_now(s).get('m'))
check('key press in standby -> line tracking (mode 2), twice', modes_seen == [2, 2], modes_seen)
ask(s, '{"N":100}', 40)
check('no resets / crash', not s.resets and not s.dead, (s.resets, s.dead))
s.close(); summary()
