/* The simulated robot behind the demo: one car in one room, answering the same requests as the real ESP32 + Arduino pair.
   The two screens of the demo are the robot's real web page; only their network calls end up here (shim.js).
   Units: cm, ms, degrees. Heading 0 = up the plan (+y), clockwise positive. Head angle 90 = ahead, smaller = right.
   Needs MapSim (tests/page/mapsim.js: the room, the sonar and a copy of the robot's map builder), which build.py puts in front. */
const World = (function () {
  'use strict';
  const { Mapper, speedCms, ray, distToWall, ROOM } = MapSim;
  const rad = d => d * Math.PI / 180, clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
  const B = { x0: -150, y0: -100, x1: 250, y1: 300 };            // the room
  const LINE = { x: 85, y: 140, r: 105, w: 1.5 };                // the black line on the floor: a circle
  const FL = { LIFT: 1, BATT: 2, GUARD: 4, GYRO: 8, SONAR: 16, TURN: 32, SCAN: 64, GON: 128 };
  const HEAD_FWD = 8, CAR_R = 9, SPIN = 3.2;                     // SPIN: degrees per second for each cm/s of wheel speed difference / 2
  const DEF = { 1: 255, 2: 1, 3: 15, 4: 40, 5: 20, 6: 1, 7: 50, 8: 250, 9: 500, 10: 25, 11: 130, 12: 100, 13: 1, 15: 1, 16: 60, 17: 12, 18: 350, 19: 200, 20: 200 };

  /* people (invented): everyone sits on the floor, so the low camera sees their faces */
  const PEOPLE = [
    { id: 'k1', en: 'Sara', ar: 'سارة', x: -60, y: 262, look: { skin: '#f0c19a', hair: '#3b2417', shirt: '#6fe3c1', style: 'long' } },
    { id: 'k2', en: 'Omar', ar: 'عمر', x: 222, y: 180, look: { skin: '#d9a074', hair: '#1f1712', shirt: '#ffb86b', style: 'short' } },
    { id: '?', en: 'Visitor', ar: 'زائر', x: -108, y: -68, look: { skin: '#e8b48c', hair: '#8a5a2b', shirt: '#b8a4ff', style: 'cap' } }
  ];
  const START = PEOPLE.map(p => [p.x, p.y]);

  /* ───────── the dances (the same table as Modes.cpp) ───────── */
  const MOVES = [[0, 0, 0], [70, 70, 0], [-70, -70, 0], [85, -85, 0], [-85, 85, 0], [80, -80, 1], [70, 70, 1], [95, 35, 2], [-95, -35, 2],
                 [95, 45, 0], [45, 95, 0], [100, -100, 0], [-100, 100, 0], [60, -60, 1], [50, 50, 0], [-50, -50, 0]];
  // [move, head, light, half beats]
  const DANCE = [
    [[0, 4, 1, 8], [13, 8, 2, 8], [3, 6, 1, 6], [4, 7, 1, 6], [14, 9, 4, 4], [15, 9, 4, 4], [0, 5, 3, 4]],
    [[5, 8, 2, 12], [6, 9, 1, 8], [5, 5, 3, 8], [0, 15, 5, 4], [13, 8, 1, 12], [0, 1, 4, 2]],
    [[3, 12, 1, 10], [0, 5, 3, 3], [4, 12, 1, 10], [0, 5, 3, 3], [7, 4, 4, 8], [8, 4, 4, 8], [11, 14, 1, 4], [12, 13, 1, 4], [0, 1, 5, 2]],
    [[0, 13, 6, 4], [0, 1, 7, 2], [0, 14, 6, 4], [0, 1, 7, 2], [15, 6, 6, 6], [0, 10, 5, 4], [14, 7, 1, 6], [5, 8, 3, 8], [0, 11, 4, 4]],
    [[5, 8, 2, 8], [11, 12, 1, 6], [12, 12, 1, 6], [6, 5, 3, 8], [7, 4, 4, 6], [8, 4, 4, 6], [13, 5, 2, 8], [3, 15, 1, 8], [4, 15, 1, 8], [0, 1, 7, 4]]
  ];
  const hue = h => 'hsl(' + (((h % 256) + 256) % 256 * 360 / 256).toFixed(0) + ' 100% 60%)';

  /* ───────── the car ───────── */
  const C = { t: 0 };
  let P, mapper, ring, seq, faces;

  C.reset = function () {
    P = Object.assign({}, DEF);
    Object.assign(C, { x: 0, y: 0, h: 0, yaw0: 0, v: 0, m: 0, p: 90, pt: 90, pAt: 0, a: 0, b: 0, L: 0, R: 0, d: 200, g: 15, gs: 40, guard: false, lift: false,
                       batt: 7.92, sub: '', subAt: C.t, drive: null, turn: null, task: null, scan: null, cal: null, led: null, hue: 0, dance: null, lastLine: 0, lostAt: 0,
                       trail: [], appAt: 0, best: null, far: 0 });
    PEOPLE.forEach((p, i) => { p.x = START[i][0]; p.y = START[i][1]; });
    const r = mapper ? mapper.rev + 1 : 0;
    mapper = new Mapper(256); mapper.rev = r;
    mapper.setTopSpeed(P[16]);
  };
  const heading = () => C.h - C.yaw0;
  const sub = s => { C.sub = s; C.subAt = C.t; };
  const pan = a => { a = clamp(Math.round(a), 10, 170); if (a !== C.pt) { C.pt = a; C.pAt = C.t; } };
  const settled = ms => C.p === C.pt && C.t - C.pAt >= (ms || 0);

  /* replies: a ring both pages read from, each at its own pace, like the bridge's buffer */
  function say(s) { ring.push([++seq, s]); if (ring.length > 80) ring.shift(); }
  const done = (H, err) => { if (H) say('{' + H + (err ? '_err' + err : '_ok') + '}'); };
  function endTask(err, val) {
    const k = C.task; C.task = null;
    if (k && k.H) say('{' + k.H + '_' + (err ? 'err' + err : val === undefined ? 'ok' : val) + '}');
  }
  function cancel() { C.turn = C.scan = C.cal = null; C.drive = null; C.L = C.R = 0; endTask(5); }

  C.setMode = function (m, arg) {
    cancel();
    C.m = m; C.led = null; C.best = null; C.tgt = 0; C.lostAt = 0; C.lastLine = 0; C.searches = 0; C.far = 0;
    sub('enter');
    if (m >= 2) pan(90);
    C.dance = m === 5 ? { only: arg | 0, r: arg || 1, i: -1, u: 0, n: 0, q: -1, t0: C.t, next: C.t } : null;
  };
  C.stop = function () { C.setMode(0); };
  function startTurn(deg, pwm, ms, then) { C.turn = { to: C.h + deg, pwm: pwm || 170, end: C.t + ms, then }; }

  function rayPeople(ox, oy, b) {
    const dx = Math.sin(rad(b)), dy = Math.cos(rad(b));
    let best = Infinity;
    for (const p of PEOPLE) {
      const ex = p.x - ox, ey = p.y - oy, s = ex * dx + ey * dy, c2 = ex * ex + ey * ey - s * s;
      if (s > 0 && c2 < 196) best = Math.min(best, Math.max(1, s - Math.sqrt(196 - c2)));
    }
    return best;
  }
  function sonar() {                                             // nearest echo inside a cone of ±10°
    const hb = C.h + 90 - C.p, ox = C.x + HEAD_FWD * Math.sin(rad(C.h)), oy = C.y + HEAD_FWD * Math.cos(rad(C.h));
    let best = Infinity;
    for (let s = -10; s <= 10; s += 2) best = Math.min(best, ray(ox, oy, hb + s), rayPeople(ox, oy, hb + s));
    return best >= 200 ? 200 : Math.max(2, Math.round(best));
  }
  const gap = (x, y) => Math.min(distToWall(x, y), ...PEOPLE.map(p => Math.hypot(p.x - x, p.y - y) - 13));
  function lineBits() {                                          // left 1, middle 2, right 4
    let bits = 0;
    const s = Math.sin(rad(C.h)), c = Math.cos(rad(C.h));
    [-1.4, 0, 1.4].forEach((o, i) => {
      const x = C.x + 7 * s + o * c, y = C.y + 7 * c - o * s;
      if (Math.abs(Math.hypot(x - LINE.x, y - LINE.y) - LINE.r) <= LINE.w) bits |= 1 << i;
    });
    return bits;
  }

  /* what each mode asks of the wheels (the same states as Modes.cpp, shortened) */
  function avoid(el) {
    switch (C.sub) {
      case 'enter': C.L = C.R = 0; pan(90); if (settled(300)) sub('cruise'); break;
      case 'cruise': C.L = C.R = P[11]; if (settled(100) && C.d <= P[10]) { C.L = C.R = 0; sub('brake'); } break;
      case 'brake': C.L = C.R = 0; if (el > 300) { pan(30); sub('right'); } break;
      case 'right': if (settled(350)) { C.dR = C.d; pan(150); sub('left'); } break;
      case 'left': if (settled(350)) { C.dL = C.d; pan(90); sub(Math.max(C.dR, C.dL) >= P[10] + 15 ? 'go' : 'back'); } break;
      case 'back': C.L = C.R = -P[11]; if (el > 700) { C.L = C.R = 0; C.far = 130; sub('go'); } break;
      case 'go': startTurn((C.dR >= C.dL ? 1 : -1) * (C.far || 70), 170, 3000, () => sub('enter')); C.far = 0; sub('turning'); break;
    }
  }
  const LOOK = [50, 130, 20, 160];
  function follow() {
    switch (C.sub) {
      case 'enter': C.L = C.R = 0; pan(90); if (settled(250)) { C.lostAt = 0; sub('track'); } break;
      case 'track': {
        const hit = C.tgt ? C.d <= 80 && C.d <= C.tgt + 20 : C.d <= 50;
        if (hit) {
          C.tgt = C.d; C.lostAt = 0; C.searches = 0;
          const err = C.d - 25;
          C.L = C.R = err > 4 ? Math.min(P[11], 70 + 3 * (err - 4)) : err < -4 ? -Math.min(120, 70 + 3 * (-err - 4)) : 0;
        } else {
          C.L = C.R = 0;
          if (!C.tgt) break;
          if (!C.lostAt) C.lostAt = C.t;
          if (C.t - C.lostAt >= 500) { C.si = 0; C.best = null; pan(LOOK[0]); sub('search'); }
        }
        break;
      }
      case 'search':
        if (!settled(250)) break;
        if (!C.best || C.d < C.best[0]) C.best = [C.d, C.p];
        if (++C.si < LOOK.length) { pan(LOOK[C.si]); break; }
        if (C.best[0] <= 80 && C.best[0] <= C.tgt + 30) { C.tgt = C.best[0]; pan(90); startTurn(90 - C.best[1], 150, 3000, () => sub('enter')); sub('turning'); }
        else { if (++C.searches >= 3) C.tgt = 0; sub('enter'); }
        break;
    }
  }
  function line() {
    const b = C.s, l = b & 1, m = b & 2, r = b & 4, v = P[12];
    if (b) {
      C.lostAt = 0;
      if (m && l && !r) { C.L = v / 2; C.R = v; C.lastLine = -1; }
      else if (m && r && !l) { C.L = v; C.R = v / 2; C.lastLine = 1; }
      else if (!m && r && !l) { C.L = v; C.R = -v; C.lastLine = 1; }
      else if (!m && l && !r) { C.L = -v; C.R = v; C.lastLine = -1; }
      else C.L = C.R = v;
      return;
    }
    if (!C.lostAt) C.lostAt = C.t;
    const t = C.t - C.lostAt, f = C.lastLine || 1, w = t < 150 ? 0 : t < 1350 ? f * v : t < 3200 ? -f * v : 0;
    C.L = w; C.R = -w;
  }
  function dance() {
    const D = C.dance;
    while (C.t >= D.next) {
      D.next += 125; D.q++;
      if (D.q === 0 || ++D.u >= D.n) {
        if (++D.i >= DANCE[D.r - 1].length) { D.i = 0; if (!D.only) D.r = D.r % 5 + 1; }
        D.step = DANCE[D.r - 1][D.i]; D.n = D.step[3] * 2; D.u = 0;
        if (D.step[2] === 4) C.hue += 85;
      }
      const ph = (D.q >> 1) & 1, mv = MOVES[D.step[0]], k = D.u / (D.n - 1);
      let l = mv[0], r = mv[1];
      if (ph && mv[2] === 1) { l = -l; r = -r; } else if (ph && mv[2] === 2) { const t = l; l = r; r = t; }
      C.L = l * 1.4; C.R = r * 1.4;
      const a = [0, 90, 50, 130, ph ? 60 : 120, D.q & 1 ? 76 : 104, 25 + 130 * k, 155 - 130 * k, ph ? 50 : 130, ph ? 72 : 108,
                 k < 0.5 ? 20 : 90, k < 0.5 ? 160 : 90, 30 + ((D.q >> 1) * 37) % 121, 15, 165, D.q & 4 ? 30 : 150][D.step[1]];
      if (a) pan(a);
      if (D.step[2] === 1) C.hue += 13;
      C.led = [hue(C.hue), hue(C.hue), ph ? '#000' : hue(C.hue), D.q & 1 ? '#000' : '#fff', hue(C.hue), D.q & 2 ? '#000' : hue(C.hue), '#000', '#fff'][D.step[2]];
    }
  }

  function step(dt) {
    C.t += dt;
    C.s = C.lift ? 7 : lineBits();
    C.d = C.lift ? 0 : sonar();
    C.guard = false;
    const el = C.t - C.subAt;

    if (C.lift) { C.L = C.R = 0; C.drive = null; if (C.turn || C.cal || C.scan) cancel(); if (C.m === 3 || C.m === 4) sub('enter'); }
    else if (C.turn) {                                           // gyro turn: slows near the target
      const T = C.turn, e = T.to - C.h;
      if (Math.abs(e) < 1.5 || C.t > T.end) {
        C.turn = null; C.L = C.R = C.a = C.b = 0;
        if (T.then) T.then(Math.abs(e) < 6 ? 0 : 4);
      } else { const w = Math.sign(e) * Math.max(70, T.pwm * Math.min(1, Math.sqrt(Math.abs(e) / 60))); C.L = w; C.R = -w; }
    } else if (C.cal) {                                          // top speed test towards a wall
      C.L = C.R = 255;
      if (C.d < 50 || C.t > C.cal.end) { C.cal = null; C.L = C.R = 0; P[16] = 58; mapper.setTopSpeed(58); endTask(0, 58); }
    } else if (C.m === 1) {
      if (C.drive && C.t - C.drive.at > P[9]) C.drive = null;    // no news from the phone: stop by itself
      const f = C.drive ? C.drive.f : 0, s = C.drive ? C.drive.s : 0;
      C.L = clamp(f + s, -255, 255); C.R = clamp(f - s, -255, 255);
    } else if (C.m === 2) line();
    else if (C.m === 3) avoid(el);
    else if (C.m === 4) follow();
    else if (C.m === 5) dance();
    else C.L = C.R = 0;

    if (C.scan) {                                                // radar sweep
      const S = C.scan;
      if (settled(60)) {
        say('{"A":' + C.p + ',"C":' + C.d + '}');
        S.a += S.st;
        if (S.a > S.to) { C.scan = null; pan(90); endTask(0); } else pan(S.a);
      }
    }

    // distance guard: the faster the car, the earlier it brakes
    const k = P[15] ? Math.max(0, C.v) / P[16] : 0;
    C.g = Math.round(P[3] + P[17] * k * k); C.gs = Math.max(C.g + 5, Math.round(P[4] + P[17] * 2 * k * k));
    let L = C.L, R = C.R;
    const fwd = (L + R) / 2;
    if (P[2] && C.m === 1 && !C.turn && !C.cal && fwd > 0 && Math.abs(C.p - 90) <= 25 && C.d < C.gs) {
      const q = C.d <= C.g ? 0 : Math.max(0.35, (C.d - C.g) / (C.gs - C.g)), cut = fwd * (1 - q);
      L -= cut; R -= cut; C.guard = true;
    }
    const lim = P[1], slew = (now, to) => {
      to = clamp(to, -lim, lim);
      const ms = Math.abs(to) < Math.abs(now) ? P[19] : P[18], s = P[6] ? 255 * dt / Math.max(60, ms) : 510;
      return now < to ? Math.min(to, now + s) : Math.max(to, now - s);
    };
    C.a = slew(C.a, L); C.b = slew(C.b, R);

    const s = 0.3 * dt;                                          // head servo: 300 degrees a second
    if (C.p !== C.pt) { C.p = C.p < C.pt ? Math.min(C.pt, Math.round(C.p + s)) : Math.max(C.pt, Math.round(C.p - s)); if (C.p === C.pt) C.pAt = C.t; }

    const vl = speedCms(C.a, 60, C.batt), vr = speedCms(C.b, 60, C.batt);
    C.v += ((vl + vr) / 2 - C.v) * Math.min(1, dt / 120);
    C.h += (vl - vr) / 2 * SPIN * dt / 1000;
    if (!C.lift) {
      const ds = C.v * dt / 1000, nx = C.x + ds * Math.sin(rad(C.h)), ny = C.y + ds * Math.cos(rad(C.h)), here = gap(C.x, C.y);
      const ok = (x, y) => { const q = gap(x, y); return q > CAR_R || q > here; };
      if (ok(nx, ny)) { C.x = nx; C.y = ny; } else if (ok(nx, C.y)) C.x = nx; else if (ok(C.x, ny)) C.y = ny; else C.v = 0;
    }
    C.batt = Math.max(7.45, C.batt - dt * (C.a || C.b ? 2.2e-6 : 4e-7));
    const q = C.trail[C.trail.length - 1];
    if (!C.lift && (!q || Math.hypot(q[0] - C.x, q[1] - C.y) > 3)) { C.trail.push([C.x, C.y]); if (C.trail.length > 500) C.trail.shift(); }
  }

  C.frame = function () {
    let y = Math.round(heading() * 10) % 3600; if (y > 1800) y -= 3600; else if (y <= -1800) y += 3600;
    const f = FL.GYRO | FL.SONAR | (P[2] ? FL.GON : 0) | (C.lift ? FL.LIFT : 0) | (C.guard ? FL.GUARD : 0) | (C.turn ? FL.TURN : 0) | (C.scan ? FL.SCAN : 0);
    return '{"m":' + C.m + ',"d":' + C.d + ',"v":' + Math.round(C.batt * 100) + ',"y":' + y + ',"s":' + (C.s | 0) + ',"p":' + C.p + ',"f":' + f +
      ',"a":' + Math.round(C.a) + ',"b":' + Math.round(C.b) + ',"g":' + C.g + ',"h":' + C.gs +
      (C.dance ? ',"k":' + (Math.round((C.t - C.dance.t0) / 8) & 65535) + ',"j":' + C.dance.r : '') + '}';
  };
  C.light = function () { return C.led || ['#9400d3', '#9400d3', '#00ff00', '#ffc800', '#3050ff', '#ff0080'][C.m]; };

  let acc = 0, feedAt = 0, appWas = false;
  C.tick = function (dt) {                                       // real time in, fixed 25 ms steps inside
    acc = Math.min(acc + dt, 300);
    while (acc >= 25) {
      acc -= 25; step(25);
      if ((feedAt += 25) >= 50) { feedAt = 0; mapper.feed(C.frame(), Math.round(C.t)); }
    }
    const app = performance.now() - C.appAt < 2000;              // the phone went quiet: manual driving stops, the modes go on
    if (appWas && !app && C.m < 2) cancel();
    appWas = app;
  };

  /* ───────── commands (the same numbers as Protocol.cpp) ───────── */
  function command(o) {
    const H = o.H || '';
    switch (o.N) {
      case 10: {
        const f = clamp(o.D1 | 0, -255, 255), s = clamp(o.D2 | 0, -255, 255);
        if (!f && !s) { if (C.m === 1 && !C.turn && !C.cal) C.drive = null; return; }
        if (C.lift) return;
        if (C.scan || C.turn || C.cal) cancel();
        if (C.m !== 1) C.setMode(1);
        C.drive = { f, s, at: C.t };
        return;
      }
      case 11: if (!(o.D1 >= 0 && o.D1 <= 5) || (o.D1 === 5 && (o.D2 | 0) > 5)) return done(H, 3); C.setMode(o.D1, o.D2 | 0); return done(H);
      case 18: C.setMode(5, clamp(o.D1 | 0, 0, 5)); return done(H);
      case 12: return say(o.D1 ? JSON.stringify({ H, I: 'NASSAR_CAR', V: '2.3.0', W: 5, G: 1, U: 1, X: 0 }) : '{' + H + '_pong}');
      case 13: if (C.lift || C.m > 1) return done(H, 2); cancel(); C.task = { H }; startTurn(o.D1 | 0, o.D2 | 0, o.T || 4000, e => endTask(e)); return;
      case 14: {
        if (C.lift || C.m > 1) return done(H, 2);
        cancel(); C.task = { H };
        const a = clamp(o.D1 === undefined ? 10 : o.D1, 10, 170); C.scan = { a, to: clamp(o.D2 || 170, a, 170), st: clamp(o.D3 || 10, 5, 45) }; pan(a); return;
      }
      case 15: if (C.scan || C.m === 3 || C.m === 4) return done(H, 2); pan(o.D1 | 0); return done(H);
      case 16:
        if (o.D1 === 0 && o.D2 === 1) { P = Object.assign({}, DEF); mapper.setTopSpeed(P[16]); return done(H); }
        if (P[o.D1] === undefined) return done(H, 3);
        if (o.D2 !== undefined) { P[o.D1] = o.D2 | 0; if (P[4] < P[3] + 5) P[4] = P[3] + 5; if (o.D1 === 16) mapper.setTopSpeed(P[16]); }
        return say('{' + H + '_' + P[o.D1] + '}');
      case 17: C.led = o.D1 < 0 ? null : 'rgb(' + [o.D1, o.D2, o.D3].map(v => clamp(v | 0, 0, 255)).join(',') + ')'; return done(H);
      case 19: return done(H);
      case 20: if (o.D1 === 1) { C.yaw0 = C.h; return done(H); } setTimeout(() => done(H), 1500); return;
      case 24: if (C.lift || C.m > 1) return done(H, 2); if (C.d < 100 || C.d > 190) return done(H, 7); C.setMode(1); C.task = { H }; C.cal = { end: C.t + 6000 }; return;
      case 100: C.stop(); return done(H);
      case 101: if (C.m < 2) cancel(); return done(H);
      default: return done(H, 3);
    }
  }

  /* ───────── the camera ───────── */
  const VW = 640, VH = 480, W0 = 320, H0 = 240, F0 = 266, F1 = F0 * 2, HOR0 = 146, HOR = HOR0 * 2, CAM = 14, CEIL = 240;
  const lo = document.createElement('canvas'); lo.width = W0; lo.height = H0;
  const lg = lo.getContext('2d'), im = lg.createImageData(W0, H0), px = im.data;
  const hi = document.createElement('canvas'); hi.width = VW; hi.height = VH;
  const hg = hi.getContext('2d');
  const low = [];                                                // per column: the low things in view (box, shelf): [depth, top row]
  const WALL = [[206, 186, 222], [168, 204, 212], [238, 214, 178], [196, 216, 178]];       // south, east, north, west
  const SHADE = [0.92, 0.84, 1, 0.88];
  const BOOKS = [[198, 84, 92], [84, 132, 190], [226, 178, 84], [104, 166, 128], [150, 120, 190], [222, 214, 196]];

  function wallColor(i, u, v, o) {                               // u along the wall, v height
    const c = WALL[i];
    let r = c[0], g = c[1], b = c[2];
    if (v < 9) { r = g = 238; b = 232; }                         // skirting board
    else if (i === 2 && u > 96 && u < 214 && v > 78 && v < 178) {                          // window (north)
      const fr = u < 101 || u > 209 || v < 83 || v > 173 || Math.abs(u - 155) < 2.5 || Math.abs(v - 128) < 2.5;
      if (fr) { r = g = b = 248; } else { const k = (v - 83) / 90; r = 190 - 70 * k; g = 222 - 40 * k; b = 250; if (v < 100) { r = 120; g = 176; b = 112; } }
    } else if (i === 0 && u > 60 && u < 150 && v < 205) {                                   // door (south)
      r = 156; g = 108; b = 72;
      if (u < 66 || u > 144 || v > 199) { r = 236; g = 228; b = 214; } else if (Math.hypot(u - 134, v - 98) < 4) { r = 244; g = 208; b = 96; }
    } else if (i === 1 && u > 120 && u < 270 && v > 60 && v < 150) {                        // pictures (east)
      const q = (u - 120) % 75;
      if (q < 55) { if (q < 4 || q > 51 || v < 64 || v > 146) { r = 92; g = 66; b = 54; } else if (Math.hypot(q - 27, v - 108) < 17) { r = 255; g = 176; b = 84; } else { r = 86; g = 120; b = 168; } }
    } else if (i === 3 && Math.floor(u / 16) % 2) { r -= 12; g -= 8; b -= 12; }             // stripes (west)
    o[0] = r; o[1] = g; o[2] = b;
  }
  function lowColor(shelf, u, v, o) {
    if (!shelf) { o[0] = 212; o[1] = 158; o[2] = 98; if (Math.abs(u % 50 - 25) < 2.5) { o[0] = 236; o[1] = 206; o[2] = 156; } else if (v > 33) { o[0] = 180; o[1] = 128; o[2] = 76; } return; }
    const q = v % 26;
    if (q < 3 || u < 3 || u % 60 > 57) { o[0] = 134; o[1] = 92; o[2] = 62; return; }
    const n = Math.floor(u / 4.5) + Math.floor(v / 26) * 7, c = BOOKS[(n * 5 + (n >> 2)) % 6];
    if (q > 17 + (n * 7) % 7) { o[0] = 74; o[1] = 52; o[2] = 40; } else { o[0] = c[0]; o[1] = c[1]; o[2] = c[2]; }
  }
  // the nearest crossing of one view ray with the segments a..b: [depth, distance along the segment, segment]
  function cross(cx, cy, dx, dy, a, b) {
    let t0 = Infinity, hit = null;
    for (let i = a; i < b; i++) {
      const s = ROOM[i], ex = s[2] - s[0], ey = s[3] - s[1], den = dx * ey - dy * ex;
      if (Math.abs(den) < 1e-9) continue;
      const t = ((s[0] - cx) * ey - (s[1] - cy) * ex) / den, u = ((s[0] - cx) * dy - (s[1] - cy) * dx) / den;
      if (t > 1 && u >= 0 && u <= 1 && t < t0) { t0 = t; hit = [t, u * Math.hypot(ex, ey), i]; }
    }
    return hit;
  }
  const LOWS = [[4, 8, 35, false], [8, 11, 78, true]];           // segments, height, is it the shelf
  function eye() {
    const s = Math.sin(rad(C.h)), c = Math.cos(rad(C.h)), b = rad(C.h + 90 - C.p);
    return { x: C.x + HEAD_FWD * s, y: C.y + HEAD_FWD * c, fx: Math.sin(b), fy: Math.cos(b), z: C.lift ? CAM + 34 : CAM };
  }
  function scene(E) {
    const o = [0, 0, 0], cam = E.z;
    for (let x = 0; x < W0; x++) {
      const q = (x + 0.5 - W0 / 2) / F0, dx = E.fx + E.fy * q, dy = E.fy - E.fx * q;
      const w = cross(E.x, E.y, dx, dy, 0, 4) || [600, 0, 0], wt = w[0];
      const yTop = HOR0 - (CEIL - cam) * F0 / wt, yBot = HOR0 + cam * F0 / wt, sh = SHADE[w[2]] * (1.06 - Math.min(0.42, wt / 1300));
      for (let y = 0; y < H0; y++) {
        const k = (y * W0 + x) * 4;
        let l = sh;
        if (y < yTop) { o[0] = 236; o[1] = 232; o[2] = 240; l = 0.9; }
        else if (y < yBot) wallColor(w[2], w[1], cam - (y + 0.5 - HOR0) * wt / F0, o);
        else {
          const t = cam * F0 / (y + 0.5 - HOR0), gx = E.x + dx * t, gy = E.y + dy * t, off = Math.abs(Math.hypot(gx - LINE.x, gy - LINE.y) - LINE.r);
          l = 1.02 - Math.min(0.3, t / 1100);
          if (off < LINE.w + t * 0.002) { o[0] = o[1] = 34; o[2] = 40; }
          else {
            const a = (gx + 1000) % 50, b = (gy + 1000) % 50, e = 0.6 + t * 0.004, n = (Math.floor((gx + 1000) / 50) * 7 + Math.floor((gy + 1000) / 50) * 13) % 5;
            if (a < e || b < e) { o[0] = 186; o[1] = 168; o[2] = 146; } else { o[0] = 218 + n * 2; o[1] = 202 + n * 2; o[2] = 180 + n; }
          }
        }
        px[k] = o[0] * l; px[k + 1] = o[1] * l; px[k + 2] = o[2] * l; px[k + 3] = 255;
      }
      const list = low[x] = [];
      for (const L of LOWS) { const h = cross(E.x, E.y, dx, dy, L[0], L[1]); if (h && h[0] < wt) list.push([h[0], HOR0 - (L[2] - cam) * F0 / h[0], h, L]); }
      list.sort((a, b) => b[0] - a[0]);
      for (const [t, top, h, L] of list) {
        const y1 = Math.min(H0, HOR0 + cam * F0 / t), l = (1.04 - Math.min(0.4, t / 1200)) * ((h[2] & 1) ? 0.8 : 1);
        for (let y = Math.max(0, Math.ceil(top)); y < y1; y++) {
          lowColor(L[3], h[1], cam - (y + 0.5 - HOR0) * t / F0, o);
          const k = (y * W0 + x) * 4;
          px[k] = o[0] * l; px[k + 1] = o[1] * l; px[k + 2] = o[2] * l;
        }
      }
    }
    lg.putImageData(im, 0, 0);
    hg.imageSmoothingEnabled = true; hg.imageSmoothingQuality = 'high';
    hg.drawImage(lo, 0, 0, VW, VH);
  }

  /* a cartoon head, centre (0,0), 1 unit = 1 cm: used by the video, the plan and the profile pictures */
  function head(g, L, t) {
    const ell = (x, y, rx, ry, c, a0, a1) => { g.fillStyle = c; g.beginPath(); g.ellipse(x, y, rx, ry, 0, a0 || 0, a1 === undefined ? 6.3 : a1); g.fill(); };
    if (L.style === 'long') { ell(0, 1, 14.5, 15, L.hair); g.fillRect(-14.5, 0, 6, 17); g.fillRect(8.5, 0, 6, 17); }
    ell(-11.6, 1.5, 2.6, 3.4, L.skin); ell(11.6, 1.5, 2.6, 3.4, L.skin);
    ell(0, 0, 11.6, 12.6, L.skin);
    if (L.style === 'long') {
      ell(0, -5.4, 12.4, 8.6, L.hair, Math.PI, 2 * Math.PI);
      g.fillStyle = L.hair; g.beginPath(); g.moveTo(-12.4, -5.6); g.quadraticCurveTo(-3, -2, 1, -9); g.quadraticCurveTo(5, -3, 12.4, -5.6); g.lineTo(10, -12); g.lineTo(-10, -12); g.fill();
      ell(9.6, -11, 3.4, 3.4, '#ff6477');
    }
    if (L.style === 'short') { ell(0, -4.6, 12.3, 9.6, L.hair, Math.PI, 2 * Math.PI); for (let i = -2; i <= 2; i++) ell(i * 4.6, -5.2, 3, 2.6, L.hair); }
    if (L.style === 'cap') { ell(0, -4.4, 12.4, 10, '#5b6bd6', Math.PI, 2 * Math.PI); ell(0, -4.4, 15, 2.8, '#4655b8'); }
    const blink = t && (t % 3700) < 130;
    ell(-4.4, 0.6, 1.7, blink ? 0.3 : 2.1, '#2a1c18'); ell(4.4, 0.6, 1.7, blink ? 0.3 : 2.1, '#2a1c18');
    if (!blink) { ell(-3.9, -0.1, 0.6, 0.7, '#fff'); ell(4.9, -0.1, 0.6, 0.7, '#fff'); }
    ell(-7.2, 4.4, 2, 1.3, 'rgba(255,110,110,.38)'); ell(7.2, 4.4, 2, 1.3, 'rgba(255,110,110,.38)');
    g.strokeStyle = '#8a3d34'; g.lineWidth = 0.9; g.lineCap = 'round';
    g.beginPath(); g.arc(0, 4.2, 4, 0.35, Math.PI - 0.35); g.stroke();
    if (L.style === 'cap') { g.strokeStyle = '#2b2440'; g.lineWidth = 0.7; g.beginPath(); g.arc(-4.4, 0.6, 3.8, 0, 6.3); g.moveTo(8.2, 0.6); g.arc(4.4, 0.6, 3.8, 0, 6.3); g.moveTo(-0.6, 0.4); g.lineTo(0.6, 0.4); g.stroke(); }
  }
  const HEADZ = 50;                                              // height of the middle of the face of someone sitting
  function person(g, p, t) {                                     // origin on the floor, y down, 1 unit = 1 cm
    const L = p.look, ph = t / 420 + p.x, up = Math.sin(ph) * 3;
    g.fillStyle = 'rgba(30,20,40,.22)'; g.beginPath(); g.ellipse(0, 0, 24, 3.2, 0, 0, 6.3); g.fill();
    g.fillStyle = '#4a5578'; g.beginPath(); g.ellipse(-9, -5, 13, 5.4, 0.12, 0, 6.3); g.fill(); g.beginPath(); g.ellipse(9, -5, 13, 5.4, -0.12, 0, 6.3); g.fill();
    g.lineCap = 'round'; g.lineJoin = 'round'; g.lineWidth = 6; g.strokeStyle = L.shirt;
    g.beginPath(); g.moveTo(-10, -32); g.lineTo(-17, -20); g.lineTo(-13, -9); g.stroke();
    g.beginPath(); g.moveTo(10, -32); g.lineTo(19, -30); g.lineTo(21 + up, -43); g.stroke();
    g.fillStyle = L.skin; g.beginPath(); g.arc(21 + up, -46, 3.6, 0, 6.3); g.fill(); g.beginPath(); g.arc(-12.5, -8, 3.4, 0, 6.3); g.fill();
    g.fillStyle = L.shirt; g.beginPath(); g.moveTo(-12, -6); g.quadraticCurveTo(-14, -37, -5, -38); g.lineTo(5, -38); g.quadraticCurveTo(14, -37, 12, -6); g.closePath(); g.fill();
    g.fillStyle = L.skin; g.fillRect(-3, -41, 6, 5);
    g.save(); g.translate(0, -HEADZ); g.rotate(Math.sin(ph / 2) * 0.05); head(g, L, t + (p.x + 200) * 37); g.restore();
  }
  function project(E, p) {
    const x = p.x - E.x, y = p.y - E.y, d = x * E.fx + y * E.fy, side = x * E.fy - y * E.fx;
    return { p, d, s: F1 / d, x: VW / 2 + side * F1 / d, y: HOR + E.z * F1 / d };
  }
  C.render = function () {
    const E = eye();
    scene(E);
    const seen = PEOPLE.map(p => project(E, p)).filter(q => q.d > 12 && q.x > -30 * q.s && q.x < VW + 30 * q.s).sort((a, b) => b.d - a.d);
    for (const q of seen) {
      hg.save();
      const a = clamp(Math.floor((q.x - 28 * q.s) / 2), 0, W0 - 1), b = clamp(Math.ceil((q.x + 28 * q.s) / 2), 0, W0 - 1);
      const path = new Path2D();
      let cut = false;
      for (let x = a; x <= b; x++) {                             // hidden where the box or the shelf stands in front
        let y = H0;
        for (const l of low[x]) if (l[0] < q.d) { y = Math.min(y, l[1]); cut = true; }
        if (y > 0) path.rect(x * 2, 0, 2, y * 2);
      }
      if (cut) hg.clip(path);
      hg.translate(q.x, q.y); hg.scale(q.s, q.s); person(hg, q.p, C.t);
      hg.restore();
    }
    const v = hg.createRadialGradient(VW / 2, VH / 2, VH * 0.45, VW / 2, VH / 2, VH * 0.86);
    v.addColorStop(0, 'rgba(20,12,30,0)'); v.addColorStop(1, 'rgba(20,12,30,.34)');
    hg.fillStyle = v; hg.fillRect(0, 0, VW, VH);
    return hi;
  };

  /* ───────── faces: the simulator knows who sits where; on the robot this is the job of the ESP32-S3 ───────── */
  function look() {
    const E = eye(), out = [];
    for (const p of PEOPLE) {
      const q = project(E, p), w = 23 * q.s;
      if (q.d < 25 || w < 15) continue;
      const cx = q.x, cy = q.y - HEADZ * q.s, dz = HEADZ - E.z;
      if (cx < w * 0.2 || cx > VW - w * 0.2 || cy < w * 0.15 || cy > VH) continue;
      const col = low[clamp(Math.floor(cx / 2), 0, W0 - 1)] || [];
      if (col.some(l => l[0] < q.d && E.z + dz * l[0] / q.d < l[3][2])) continue;           // hidden behind the box or the shelf
      const j = () => (Math.random() - 0.5) * w * 0.04, known = files.kids.some(k => k.id === p.id), id = w < 30 ? '' : known ? p.id : '?';
      out.push([cx - w / 2 + j(), cy - w * 0.56 + j(), cx + w / 2 + j(), cy + w * 0.58 + j()].map(Math.round)
        .concat([88 + Math.round(Math.random() * 10), id, known ? 60 + Math.round(Math.random() * 18) : 22 + Math.round(Math.random() * 9)]));
    }
    return out;
  }
  function faceApi(peek) {
    const t = performance.now(), F = faces;
    if (t - F.asked > 3000) F.st = 'off';
    if (!peek) { F.asked = t; if (F.st === 'off') { F.st = F.learned ? 'run' : 'load'; F.since = t; } }
    if (F.st === 'load' && t - F.since > 900) { F.st = 'learn'; F.since = t; }
    if (F.st === 'learn' && t - F.since > 900) { F.st = 'run'; F.learned = true; }
    if (F.st === 'run' && t - F.at > 180) { F.at = t; F.seq++; F.list = look(); }
    return { v: 1, st: F.st, w: VW, h: VH, seq: F.seq, age: Math.max(0, Math.round(t - F.at)), ms: [38, 41, 252], faces: F.st === 'run' ? F.list : [], kids: F.learned ? files.kids.map(k => [k.id, 1]) : [] };
  }

  /* ───────── family pictures: in this tab's memory only ───────── */
  const files = { kids: [], map: new Map() };
  function portrait(L) {
    const cv = document.createElement('canvas'); cv.width = cv.height = 256;
    const g = cv.getContext('2d'), bg = g.createLinearGradient(0, 0, 0, 256);
    bg.addColorStop(0, '#3a2c5c'); bg.addColorStop(1, '#241b3a'); g.fillStyle = bg; g.fillRect(0, 0, 256, 256);
    g.translate(128, 122); g.scale(7.2, 7.2);
    g.fillStyle = L.shirt; g.beginPath(); g.ellipse(0, 21, 13, 9, 0, 0, 6.3); g.fill();
    head(g, L, 0);
    return cv;
  }
  function bytesOf(cv) { const s = atob(cv.toDataURL('image/jpeg', 0.9).split(',')[1]), u = new Uint8Array(s.length); for (let i = 0; i < s.length; i++) u[i] = s.charCodeAt(i); return u; }
  function store(name, u8) {
    const old = files.map.get(name); if (old) URL.revokeObjectURL(old.url);
    const type = /\.json$/.test(name) ? 'application/json' : /\.png$/.test(name) ? 'image/png' : 'image/jpeg';
    files.map.set(name, { size: u8.length, url: URL.createObjectURL(new Blob([u8], { type })) });
    if (name === 'kids.json') { try { files.kids = JSON.parse(new TextDecoder().decode(u8)).kids || []; } catch (e) { /* keep the old list */ } }
  }
  C.fileUrl = name => { const f = files.map.get(name); return f ? f.url : 'data:,'; };

  /* ───────── requests from the pages ───────── */
  const VIEW_OK = /^\{(?:"H":"[A-Za-z0-9]*",)?"N":(?:100|101|19|12)(?:,"D1":-?\d+)?\}$/;   // what the robot accepts from a browser
  C.denied = 0;
  C.api = function (app, method, u, body) {                      // → { status, type, body }
    const q = u.searchParams, ok = (b, type) => ({ status: 200, type: type || 'text/plain', body: b }), no = { status: 403, type: 'text/plain', body: 'view only' };
    switch (u.pathname) {
      case '/api/x': {
        let flags = 0;
        if (app) C.appAt = performance.now();
        for (const s of String(body || '').match(/\{[^{}]*\}/g) || []) {
          if (!app && !VIEW_OK.test(s)) { flags |= 32; C.denied++; continue; }
          try { command(JSON.parse(s)); } catch (e) { flags |= 4; }
        }
        const since = +(q.get('s') || 0), out = ring.filter(r => r[0] > since).map(r => r[1]);
        out.push(C.frame());
        return ok(JSON.stringify({ q: seq, f: flags, a: 0, x: 0, v: '1.4.0' }) + '\n' + out.join('\n') + '\n');
      }
      case '/api/map': {
        if ((q.has('clear') || q.has('top')) && !app) return no;
        if (+q.get('top') > 0) mapper.setTopSpeed(Math.min(250, +q.get('top')));
        if (q.get('clear') === '1') mapper.clear();
        const r = q.get('r');
        return ok(mapper.write(Mapper.maxBytes(256), r === null || +r < 0 ? 0xFFFFFFFF : +r >>> 0), 'application/octet-stream');
      }
      case '/api/face': return ok(JSON.stringify(faceApi(q.get('peek') === '1')), 'application/json');
      case '/api/cam': if (!app) return no; C.quality = [0.5, 0.72, 0.82, 0.9][+q.get('q')] || 0.72; return ok('ok');
      case '/api/kids': {
        if (method === 'POST') {
          if (!app) return no;
          if (q.get('put')) store(q.get('put'), new Uint8Array(body)); else if (q.get('del')) files.map.delete(q.get('del'));
          return ok('ok');
        }
        return ok(JSON.stringify({ ok: 1, total: 1572864, used: [...files.map.values()].reduce((a, f) => a + f.size, 0), files: [...files.map].map(([n, f]) => [n, f.size]) }), 'application/json');
      }
      default: return { status: 404, type: 'text/plain', body: '' };
    }
  };

  /* ───────── video: every subscriber gets the same pictures, like the robot's shared stream ───────── */
  const subs = new Set(), urls = [];
  let encoding = false;
  C.quality = 0.72; C.frames = 0;
  C.watch = fn => { subs.add(fn); return () => subs.delete(fn); };
  C.viewers = () => subs.size;
  C.shoot = function () {
    if (!subs.size || encoding) return;
    encoding = true;
    C.render().toBlob(function (b) {
      encoding = false;
      if (!b) return;
      const url = URL.createObjectURL(b);
      urls.push(url); C.frames++;
      while (urls.length > 24) URL.revokeObjectURL(urls.shift());
      subs.forEach(fn => { try { fn(url); } catch (e) { subs.delete(fn); } });          // a page that was closed
    }, 'image/jpeg', C.quality);
  };

  /* ───────── the plan of the room, for the panel ───────── */
  C.pick = function (x, y) {                                     // what is under the finger: the car or a person
    let best = null, d0 = 30;
    for (const p of PEOPLE) { const d = Math.hypot(p.x - x, p.y - y); if (d < d0) { d0 = d; best = p; } }
    return Math.hypot(C.x - x, C.y - y) < d0 ? C : best;
  };
  C.move = function (o, x, y) {                                  // dragged by hand: inside the room, not into things
    const r = o === C ? 16 : 18;
    x = clamp(x, B.x0 + r, B.x1 - r); y = clamp(y, B.y0 + r, B.y1 - r);
    if (distToWall(x, y) < r - 4 || (x > 60 && x < 110 && y > 120 && y < 160) || (x < -90 && y > 180 && y < 210)) return;
    o.x = x; o.y = y;
    if (o === C) { C.v = 0; C.trail = []; }
  };
  C.place = function (x, y, h) { C.x = x; C.y = y; C.h = h; C.v = C.a = C.b = 0; C.trail = []; mapper.started = false; };
  C.onLine = () => C.place(LINE.x - LINE.r, LINE.y - 7, 0);      // left side of the circle, along the line
  C.plan = function (g, W, opt) {
    const k = W / 420, X = x => (x + 160) * k, Y = y => (310 - y) * k;
    g.clearRect(0, 0, W, W);
    g.fillStyle = '#2a2142'; g.fillRect(X(B.x0), Y(B.y1), 400 * k, 400 * k);
    g.strokeStyle = 'rgba(184,164,255,.10)'; g.lineWidth = 1; g.beginPath();
    for (let i = 50; i < 400; i += 50) { g.moveTo(X(B.x0 + i), Y(B.y0)); g.lineTo(X(B.x0 + i), Y(B.y1)); g.moveTo(X(B.x0), Y(B.y0 + i)); g.lineTo(X(B.x1), Y(B.y0 + i)); }
    g.stroke();
    g.strokeStyle = '#0c0814'; g.lineWidth = Math.max(2.5, 3.4 * k); g.beginPath(); g.arc(X(LINE.x), Y(LINE.y), LINE.r * k, 0, 6.3); g.stroke();
    g.fillStyle = '#c9924f'; g.fillRect(X(60), Y(160), 50 * k, 40 * k); g.fillStyle = '#86603f'; g.fillRect(X(-150), Y(210), 60 * k, 30 * k);
    g.strokeStyle = '#f2ecfb'; g.lineWidth = 3; g.strokeRect(X(B.x0), Y(B.y1), 400 * k, 400 * k);

    if (C.trail.length > 1) { g.strokeStyle = 'rgba(111,227,193,.5)'; g.lineWidth = 2; g.beginPath(); C.trail.forEach((p, i) => (i ? g.lineTo(X(p[0]), Y(p[1])) : g.moveTo(X(p[0]), Y(p[1])))); g.stroke(); }
    const E = eye(), b = C.h + 90 - C.p, wedge = (half, r, fill) => {
      g.fillStyle = fill; g.beginPath(); g.moveTo(X(E.x), Y(E.y)); g.arc(X(E.x), Y(E.y), r * k, rad(b - half - 90), rad(b + half - 90)); g.closePath(); g.fill();
    };
    g.save(); g.beginPath(); g.rect(X(B.x0), Y(B.y1), 400 * k, 400 * k); g.clip();
    if (!C.lift) { wedge(31, 150, 'rgba(184,164,255,.12)'); wedge(10, C.d, C.d <= C.g ? 'rgba(255,100,119,.42)' : C.d < C.gs ? 'rgba(255,184,107,.38)' : 'rgba(111,227,193,.28)'); }
    g.restore();

    g.textAlign = 'center'; g.textBaseline = 'middle'; g.font = '600 ' + Math.max(12, 13 * k) + 'px ' + opt.font;
    for (const p of PEOPLE) {
      g.save(); g.translate(X(p.x), Y(p.y));
      g.fillStyle = p === opt.held ? '#5a478f' : '#3a2e5c'; g.beginPath(); g.arc(0, 0, 19 * k, 0, 6.3); g.fill();
      g.strokeStyle = p.look.shirt; g.lineWidth = 2; g.stroke();
      g.scale(k * 1.05, k * 1.05); head(g, p.look, 0); g.restore();
      const n = p[opt.lang], w = g.measureText(n).width + 12, ny = Y(p.y) + (p.y > 250 ? 1 : -1) * 30 * k, nx = clamp(X(p.x), w / 2 + 4, W - w / 2 - 4);
      g.fillStyle = 'rgba(21,16,31,.82)'; g.fillRect(nx - w / 2, ny - 9, w, 18); g.fillStyle = '#f2ecfb'; g.fillText(n, nx, ny + 0.5);
    }

    g.save(); g.translate(X(C.x), Y(C.y)); g.rotate(rad(C.h)); if (C.lift) g.scale(1.25, 1.25); g.scale(k, k);
    g.shadowColor = C.light(); g.shadowBlur = C.light() === '#000' ? 0 : 18 * k;
    g.fillStyle = '#f2ecfb'; g.beginPath(); g.roundRect(-8, -11, 16, 22, 3); g.fill(); g.shadowBlur = 0;
    g.fillStyle = '#15101f'; [[-11, -9], [8, -9], [-11, 3], [8, 3]].forEach(w => g.fillRect(w[0], w[1], 3, 7));
    g.save(); g.translate(0, -7); g.rotate(rad(90 - C.p)); g.fillStyle = '#7d63d6'; g.fillRect(-5, -3, 10, 4); g.restore();
    g.fillStyle = C.light(); g.beginPath(); g.arc(0, 4, 3.2, 0, 6.3); g.fill();
    g.restore();
  };
  C.planXY = (W, x, y) => [x * 420 / W - 160, 310 - y * 420 / W];

  C.start = function () {
    ring = []; seq = 0; faces = { st: 'off', asked: -1e9, since: 0, at: -1e9, seq: 0, list: [], learned: false };
    C.reset();
    for (const p of PEOPLE.slice(0, 2)) store(p.id + '.jpg', bytesOf(portrait(p.look)));
    store('kids.json', new TextEncoder().encode(JSON.stringify({ v: 1, kids: PEOPLE.slice(0, 2).map(p => ({ id: p.id, en: p.en, ar: p.ar, img: p.id + '.jpg' })), dancer: '', cheers: [] })));
    let last = performance.now();
    setInterval(function () { const t = performance.now(); C.tick(t - last); last = t; C.shoot(); }, 50);
  };
  C.people = PEOPLE; C.param = i => P[i]; C.mapper = () => mapper; C.line = LINE;
  return C;
})();
