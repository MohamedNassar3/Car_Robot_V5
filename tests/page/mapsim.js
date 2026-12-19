// mapsim.js — (1) a line-by-line JavaScript copy of esp32cam/NASSAR_CAR_ESP32/map_core.h (nm::Mapper)
//             (2) a virtual robot in a virtual room that behaves like the Uno's obstacle mode and sends the same status frames.
// Used by mock.js to serve /api/map exactly like the ESP32 would, and to score the map against the true room.
'use strict';

const CELL_CM = 5, SONAR_FWD_CM = 8, RANGE_MIN_CM = 4, FAR_CM = 200, FAR_FREE_CM = 150, TURN_RATE_MAX = 45, FLAG_TURN = 32;
const PATH_POINTS = 1024, HEAD_SETTLE_MS = 300, MODE_OBSTACLE = 3, FLAG_LIFT = 1, DEADBAND_PWM = 40, BATT_NOMINAL_V = 7.4;
const TAU_UP_MS = 150, TAU_DOWN_MS = 100, FORMAT_VERSION = 1, HEADER_BYTES = 28;
const ODO_WINDOW_CM = 20, STUCK_RATIO = 0.33, MAX_RATIO = 1.6, D_JUMP_CM = 6;
const L_MIN = -100, L_MAX = 100, FREE_BELOW = -10, MAYBE_ABOVE = 15, WALL_ABOVE = 40;
const f32 = Math.fround;

function parseTele(s) {
  const n = s.length;
  if (n < 4 || s[0] !== '{' || s[1] !== '"' || s[n - 1] !== '}') return null;
  const t = { m: 0, d: 0, v: 0, y: 0, p: 90, f: 0, a: 0, b: 0 };
  let seen = 0, i = 1;
  const dig = c => c >= '0' && c <= '9';
  while (i < n - 1) {
    if (s[i] !== '"' || i + 4 >= n) return null;
    const k = s[i + 1];
    if (s[i + 2] !== '"' || s[i + 3] !== ':') return null;
    i += 4;
    let neg = false;
    if (s[i] === '-') { neg = true; i++; }
    if (i >= n - 1 || !dig(s[i])) return null;
    let v = 0;
    while (i < n - 1 && dig(s[i])) { if (v < 100000000) v = v * 10 + (s.charCodeAt(i) - 48); i++; }
    if (neg) v = -v;
    switch (k) {
      case 'm': t.m = v; seen |= 1; break;
      case 'd': t.d = v; seen |= 2; break;
      case 'v': t.v = v; break;
      case 'y': t.y = v; seen |= 4; break;
      case 'p': t.p = v; seen |= 8; break;
      case 'f': t.f = v; break;
      case 'a': t.a = v; seen |= 16; break;
      case 'b': t.b = v; seen |= 32; break;
      case 'A': case 'H': case 'I': case 'B': return null;
      default: break;
    }
    if (s[i] === ',') i++;
    else if (i !== n - 1) return null;
  }
  return (seen & 63) === 63 ? t : null;
}
function wrap180(a) { while (a > 180) a -= 360; while (a <= -180) a += 360; return a; }
function speedCms(pwm, topCms, battV) {
  const a = Math.abs(pwm);
  if (a <= DEADBAND_PWM) return 0;
  let k = battV < 5 ? 1 : battV / BATT_NOMINAL_V;
  if (k < 205 / 256) k = 205 / 256;
  if (k > 307 / 256) k = 307 / 256;
  const v = (a - DEADBAND_PWM) * topCms * k / (255 - DEADBAND_PWM);
  return pwm < 0 ? -v : v;
}
const deg2rad = d => d * 0.017453292;
const code = v => (v <= FREE_BELOW ? 1 : v >= WALL_ABOVE ? 3 : v >= MAYBE_ABOVE ? 2 : 0);
const clamp16 = v => (v > 32000 ? 32000 : v < -32000 ? -32000 : Math.trunc(v < 0 ? v - 0.5 : v + 0.5));

class Mapper {
  constructor(side, odo) {
    this.odo = odo === true;   // the sonar distance correction was tried and removed from map_core.h (worse maps): off unless asked
    this.win = false; this.stuck = false; this.stuckN = 0;
    // sonar weights (tunable for experiments; the defaults are what map_core.h does)
    this.W = { spread: [-8, -4, 0, 4, 8], midFree: -6, sideFree: -3, midHit: 30, sideHit: 12, farMid: -3, farSide: -1 };
    this.side = side; this.g = new Int8Array(side * side); this.top = 60;
    this.x = 0; this.y = 0; this.th = 0; this.th0 = 0; this.vEst = 0; this.yaw = 0; this.yawRaw = 0; this.haveYaw = false;
    this.lastMs = 0; this.lastP = -1; this.pSinceMs = 0; this.active = false; this.started = false; this.lost = false; this.rev = 0;
    this.px = new Int16Array(PATH_POINTS); this.py = new Int16Array(PATH_POINTS); this.pathN = 0; this.pathHead = 0;
    this.lastPx = 1e9; this.lastPy = 1e9; this.i0 = 0xFFFF; this.j0 = 0xFFFF; this.i1 = 0; this.j1 = 0;
    this.clear();
  }
  setTopSpeed(c) { if (c >= 20 && c <= 250) this.top = c; }
  clear() {
    this.g.fill(0);
    this.x = this.y = 0; this.th0 = this.haveYaw ? this.yaw : 0; this.th = 0;
    this.pathN = this.pathHead = 0; this.lastPx = this.lastPy = 1e9;
    this.i0 = this.j0 = 0xFFFF; this.i1 = this.j1 = 0; this.lost = false;
    this.win = this.stuck = false;
    this.rev = (this.rev + 1) >>> 0;
  }
  feed(f, nowMs) { const t = parseTele(f); if (t) this.step(t, nowMs >>> 0); }
  step(t, nowMs) {
    const yaw = t.y / 10;
    if (this.haveYaw) {
      let dy = wrap180(yaw - this.yawRaw);
      if (dy > 45 || dy < -45) dy = 0;
      this.yaw += dy;
    } else { this.yaw = yaw; this.th0 = yaw; this.haveYaw = true; }
    this.yawRaw = yaw;
    const inObst = t.m === MODE_OBSTACLE, lifted = (t.f & FLAG_LIFT) !== 0;
    if (inObst && !lifted && (!this.started || this.lost)) { this.clear(); this.started = true; }
    this.active = inObst;
    const thPrev = this.th;
    this.th = this.yaw - this.th0;
    let dtMs = this.lastMs ? ((nowMs - this.lastMs) >>> 0) : 0;
    this.lastMs = nowMs ? nowMs : 1;
    if (dtMs > 1000) dtMs = 0;
    if (dtMs > 200) dtMs = 200;
    if (lifted) { this.lost = true; this.vEst = 0; dtMs = 0; }
    const vc = speedCms(0.5 * (t.a + t.b), this.top, t.v / 100);
    let ds = 0;
    if (dtMs) {
      const av = Math.abs(vc), ae = Math.abs(this.vEst);
      let k = dtMs / (av > ae ? TAU_UP_MS : TAU_DOWN_MS);
      if (k > 1) k = 1;
      this.vEst += (vc - this.vEst) * k;
      const th = deg2rad(0.5 * (thPrev + this.th));
      ds = this.vEst * dtMs / 1000;
      this.x += ds * Math.sin(th); this.y += ds * Math.cos(th);
    }
    const settled = t.p === this.lastP && ((nowMs - this.pSinceMs) >>> 0) >= HEAD_SETTLE_MS;
    const dth = this.th - thPrev;
    const spinning = (t.f & FLAG_TURN) !== 0 || (dtMs && Math.abs(dth) * 1000 > TURN_RATE_MAX * dtMs);
    if (this.odo) {
      const ahead = inObst && !lifted && settled && !spinning && t.p >= 85 && t.p <= 95 && t.d >= RANGE_MIN_CM && t.d < FAR_CM && this.vEst >= 0;
      const d = t.d;
      if (!ahead) { this.win = false; this.stuck = false; }
      else if (!this.win || this.winLastD - d > ds + D_JUMP_CM || d - this.winLastD > D_JUMP_CM) {
        this.win = true; this.winD = this.winLastD = d; this.winDs = 0; this.winX = this.x; this.winY = this.y;
      } else {
        this.winDs += ds; this.winLastD = d;
        if (this.winDs >= ODO_WINDOW_CM) {
          let r = (this.winD - d) / this.winDs;
          if (r < STUCK_RATIO) r = 0;
          if (r > MAX_RATIO) r = MAX_RATIO;
          this.x = this.winX + (this.x - this.winX) * r; this.y = this.winY + (this.y - this.winY) * r;
          this.stuck = r === 0;
          if (this.stuck) this.stuckN = (this.stuckN || 0) + 1;
          this.winD = d; this.winDs = 0; this.winX = this.x; this.winY = this.y;
        }
      }
    }
    let changed = false;
    if (this.active && !lifted) {
      changed = this.markRobot() || changed;
      changed = this.addPath() || changed;
      if (t.d >= RANGE_MIN_CM && settled && !spinning) changed = this.sonar(t.d, t.p) || changed;
    }
    if (t.p !== this.lastP) { this.lastP = t.p; this.pSinceMs = nowMs; }
    if (changed) this.rev = (this.rev + 1) >>> 0;
  }
  inside(i, j) { return i >= 0 && j >= 0 && i < this.side && j < this.side; }
  ci(x) { return Math.floor(x / CELL_CM) + this.side / 2; }
  add(i, j, delta) {
    if (!this.inside(i, j)) return false;
    const o = j * this.side + i, c = this.g[o];
    let v = c + delta;
    if (v < L_MIN) v = L_MIN;
    if (v > L_MAX) v = L_MAX;
    if (v === c) return false;
    const before = code(c);
    this.g[o] = v;
    if (this.i0 === 0xFFFF) { this.i0 = this.i1 = i; this.j0 = this.j1 = j; }
    else { if (i < this.i0) this.i0 = i; if (i > this.i1) this.i1 = i; if (j < this.j0) this.j0 = j; if (j > this.j1) this.j1 = j; }
    return code(v) !== before;
  }
  markRobot() {
    let ch = false;
    const ic = this.ci(this.x), jc = this.ci(this.y);
    for (let dj = -2; dj <= 2; dj++) for (let di = -2; di <= 2; di++) if (di * di + dj * dj <= 5) ch = this.add(ic + di, jc + dj, -20) || ch;
    return ch;
  }
  addPath() {
    const dx = this.x - this.lastPx, dy = this.y - this.lastPy;
    if (dx * dx + dy * dy < CELL_CM * CELL_CM) return false;
    this.lastPx = this.x; this.lastPy = this.y;
    this.px[this.pathHead] = clamp16(this.x); this.py[this.pathHead] = clamp16(this.y);
    this.pathHead = (this.pathHead + 1) % PATH_POINTS;
    if (this.pathN < PATH_POINTS) this.pathN++;
    return true;
  }
  sonar(d, p) {
    let ch = false;
    const far = d >= FAR_CM, freeTo = far ? FAR_FREE_CM : d - CELL_CM;
    const th = deg2rad(this.th), ox = this.x + SONAR_FWD_CM * Math.sin(th), oy = this.y + SONAR_FWD_CM * Math.cos(th);
    const bearing = this.th + (90 - p);
    const W = this.W;
    for (const sp of W.spread) {
      const mid = sp === 0, b = deg2rad(bearing + sp), sx = Math.sin(b), sy = Math.cos(b);
      let lastI = -99999, lastJ = -99999;
      const fd = far ? (mid ? W.farMid : W.farSide) : (mid ? W.midFree : W.sideFree);
      for (let s = 0; s < freeTo; s += CELL_CM * 0.5) {
        const i = this.ci(ox + s * sx), j = this.ci(oy + s * sy);
        if (i === lastI && j === lastJ) continue;
        lastI = i; lastJ = j;
        ch = this.add(i, j, fd) || ch;
      }
      if (!far) ch = this.add(this.ci(ox + d * sx), this.ci(oy + d * sy), mid ? W.midHit : W.sideHit) || ch;
    }
    return ch;
  }
  write(cap, since) {
    if (cap < HEADER_BYTES) return null;
    const full = since !== this.rev && this.i1 >= this.i0 && this.i0 !== 0xFFFF;
    let w = full ? this.i1 - this.i0 + 1 : 0, h = full ? this.j1 - this.j0 + 1 : 0;
    let np = since !== this.rev ? this.pathN : 0, cells = Math.floor((w * h + 3) / 4);
    while (np && HEADER_BYTES + np * 4 + cells > cap) np = Math.floor(np / 2);
    if (HEADER_BYTES + np * 4 + cells > cap) { w = h = 0; cells = 0; }
    const fl = (this.active ? 1 : 0) | (this.lost ? 2 : 0) | (this.i0 !== 0xFFFF ? 4 : 0) | (this.stuck ? 8 : 0);
    let hd = this.th; while (hd < 0) hd += 360; while (hd >= 360) hd -= 360;
    const o = Buffer.alloc(HEADER_BYTES + np * 4 + cells);
    o[0] = 78; o[1] = 77; o[2] = FORMAT_VERSION; o[3] = fl;
    o.writeUInt32LE(this.rev >>> 0, 4); o[8] = CELL_CM; o[9] = 0;
    o.writeUInt16LE(this.side, 10); o.writeInt16LE(clamp16(this.x), 12); o.writeInt16LE(clamp16(this.y), 14);
    o.writeUInt16LE(Math.trunc(hd * 10 + 0.5) % 3600, 16);
    o.writeUInt16LE(w ? this.i0 : 0, 18); o.writeUInt16LE(w ? this.j0 : 0, 20); o.writeUInt16LE(w, 22); o.writeUInt16LE(h, 24); o.writeUInt16LE(np, 26);
    let k = HEADER_BYTES;
    for (let q = 0; q < np; q++) {
      const idx = (this.pathHead + PATH_POINTS - np + q) % PATH_POINTS;
      o.writeInt16LE(this.px[idx], k); o.writeInt16LE(this.py[idx], k + 2); k += 4;
    }
    let c = 0;
    for (let jj = 0; jj < h; jj++) {
      const row = (this.j0 + jj) * this.side + this.i0;
      for (let ii = 0; ii < w; ii++, c++) o[k + (c >> 2)] |= code(this.g[row + ii]) << ((c & 3) * 2);
    }
    return o;
  }
  static maxBytes(side) { return HEADER_BYTES + PATH_POINTS * 4 + Math.floor((side * side + 3) / 4); }
}

// ───────────────────────── the virtual room and robot ─────────────────────────
// World frame = map frame: the robot starts at (0,0) facing +y; x to its right. Units: cm.
const ROOM = [
  [-150, -100, 250, -100], [250, -100, 250, 300], [250, 300, -150, 300], [-150, 300, -150, -100],   // 4 m × 4 m room
  [60, 120, 110, 120], [110, 120, 110, 160], [110, 160, 60, 160], [60, 160, 60, 120],                 // a box
  [-150, 180, -90, 180], [-90, 180, -90, 210], [-90, 210, -150, 210]                                  // a shelf against the left wall
];
function ray(ox, oy, b) {                       // distance to the nearest segment along bearing b (deg, 0 = +y, + = right)
  const dx = Math.sin(deg2rad(b)), dy = Math.cos(deg2rad(b));
  let best = Infinity;
  for (const [x1, y1, x2, y2] of ROOM) {
    const ex = x2 - x1, ey = y2 - y1, den = dx * ey - dy * ex;
    if (Math.abs(den) < 1e-9) continue;
    const t = ((x1 - ox) * ey - (y1 - oy) * ex) / den, u = ((x1 - ox) * dy - (y1 - oy) * dx) / den;
    if (t > 0 && u >= 0 && u <= 1 && t < best) best = t;
  }
  return best;
}
function distToWall(x, y) {
  let best = Infinity;
  for (const [x1, y1, x2, y2] of ROOM) {
    const ex = x2 - x1, ey = y2 - y1, L = ex * ex + ey * ey;
    let u = ((x - x1) * ex + (y - y1) * ey) / L; u = Math.max(0, Math.min(1, u));
    best = Math.min(best, Math.hypot(x - (x1 + u * ex), y - (y1 + u * ey)));
  }
  return best;
}

class Robot {
  constructor(opts) {
    opts = opts || {};
    this.speedErr = opts.speedErr === undefined ? 0.96 : opts.speedErr;  // true speed / speed the model believes
    this.drift = opts.drift === undefined ? 0.02 : opts.drift;            // gyro drift °/s
    this.top = 60; this.batt = 7.6; this.cone = opts.cone || 8;   // real HC-SR04: ~±8..15° depending on the surface
    this.reset();
  }
  reset() {
    this.x = 0; this.y = 0; this.h = 0; this.v = 0; this.yaw = 0; this.m = 0; this.p = 90; this.pTarget = 90;
    this.a = 0; this.b = 0; this.d = 0; this.lift = false; this.st = 'idle'; this.stT = 0; this.turnLeft = 0; this.dR = 0; this.dL = 0;
    this.t = 0;
  }
  setMode(m) { this.m = m; this.st = m === 3 ? 'cruise' : 'idle'; this.stT = this.t; this.a = this.b = 0; this.pTarget = 90; }
  sonar() {                                     // HC-SR04: nearest echo inside a ±8° cone, 200 = nothing
    const hb = this.h + (90 - this.p), ox = this.x + SONAR_FWD_CM * Math.sin(deg2rad(this.h)), oy = this.y + SONAR_FWD_CM * Math.cos(deg2rad(this.h));
    let best = Infinity;
    for (let s = -this.cone; s <= this.cone; s += 1) best = Math.min(best, ray(ox, oy, hb + s));
    return best >= FAR_CM ? FAR_CM : Math.max(2, Math.round(best));
  }
  tick(dt) {                                    // dt ms
    this.t += dt;
    const el = this.t - this.stT, settled = this.p === this.pTarget;
    if (this.m === 3 && !this.lift) {
      switch (this.st) {
        case 'cruise':
          this.a = this.b = 130; this.pTarget = 90;
          if (settled && this.d > 0 && this.d <= 25) { this.st = 'stop'; this.stT = this.t; }
          break;
        case 'stop': this.a = this.b = 0; if (el > 300) { this.st = 'scanR'; this.stT = this.t; this.pTarget = 30; } break;    // OB_BRAKE 300 ms
        case 'scanR': if (el > 700) { this.dR = this.d; this.st = 'scanL'; this.stT = this.t; this.pTarget = 150; } break;
        case 'scanL': if (el > 900) { this.dL = this.d; this.st = 'decide'; this.stT = this.t; this.pTarget = 90; } break;
        case 'decide': {                                                                   // OB_DECIDE: wider side, 25 + 15 cm = open
          const best = Math.max(this.dR, this.dL);
          this.turnDir = this.dR >= this.dL ? 1 : -1;
          if (best >= 40) { this.turnLeft = 70; this.st = 'turn'; } else { this.turnLeft = 130; this.st = 'back'; }
          this.stT = this.t;
          break;
        }
        case 'back': this.a = this.b = -130; if (el > 700) { this.a = this.b = 0; this.st = 'turn'; this.stT = this.t; } break;   // OB_BACKUP 700 ms
        case 'turn': {
          const rate = 120 * dt / 1000, step = Math.min(rate, this.turnLeft);
          this.a = 170 * this.turnDir; this.b = -170 * this.turnDir;
          this.h += step * this.turnDir; this.turnLeft -= step;
          if (this.turnLeft <= 0) { this.a = this.b = 0; this.st = 'cruise'; this.stT = this.t; }
          break;
        }
      }
    } else if (this.lift || this.m !== 3) { this.a = this.b = 0; }
    // head servo slews 300°/s
    const ps = 300 * dt / 1000;
    if (this.p < this.pTarget) this.p = Math.min(this.pTarget, Math.round(this.p + ps));
    else if (this.p > this.pTarget) this.p = Math.max(this.pTarget, Math.round(this.p - ps));
    // motion (spin: a = -b ⇒ no translation)
    const target = this.lift ? 0 : speedCms(0.5 * (this.a + this.b), this.top, this.batt) * this.speedErr;
    const k = Math.min(1, dt / (Math.abs(target) > Math.abs(this.v) ? TAU_UP_MS : TAU_DOWN_MS));
    this.v += (target - this.v) * k;
    if (!this.lift) {
      const ds = this.v * dt / 1000;
      const nx = this.x + ds * Math.sin(deg2rad(this.h)), ny = this.y + ds * Math.cos(deg2rad(this.h));
      // the car body is ~9 cm from its centre to the bumper; on contact it slides along the wall if it can, else it is stuck
      if (distToWall(nx, ny) > 9) { this.x = nx; this.y = ny; }
      else if (distToWall(nx, this.y) > 9) this.x = nx;
      else if (distToWall(this.x, ny) > 9) this.y = ny;
    }
    this.yaw = this.h + this.drift * this.t / 1000;
    this.d = this.lift ? 0 : this.sonar();
  }
  frame() {
    let y10 = Math.trunc(this.yaw * 10) % 3600;
    if (y10 > 1800) y10 -= 3600; else if (y10 < -1800) y10 += 3600;
    let f = 8 | 16 | 128;
    if (this.lift) f |= 1;
    if (this.st === 'turn') f |= 32;
    if (this.st === 'scanR' || this.st === 'scanL') f |= 64;
    return '{"m":' + this.m + ',"d":' + this.d + ',"v":' + Math.round(this.batt * 100) + ',"y":' + y10 + ',"s":0,"p":' + this.p + ',"f":' + f +
      ',"a":' + Math.round(this.a) + ',"b":' + Math.round(this.b) + ',"g":15,"h":40}';
  }
}

// How good is the map? wall cells near a true wall, and where the map thinks the robot is vs where it is
function score(mp, rb, rotDeg) {
  // the map frame is the robot's frame at the start (heading rotDeg in the world): world = R * map
  const r = deg2rad(rotDeg || 0), c = Math.cos(r), s = Math.sin(r);
  const toW = (mx, my) => [mx * c + my * s, -mx * s + my * c], toM = (wx, wy) => [wx * c - wy * s, wx * s + wy * c];
  let walls = 0, near = 0, free = 0, freeBad = 0;
  for (let j = 0; j < mp.side; j++) for (let i = 0; i < mp.side; i++) {
    const k = code(mp.g[j * mp.side + i]);
    if (!k) continue;
    const [x, y] = toW((i - mp.side / 2 + 0.5) * CELL_CM, (j - mp.side / 2 + 0.5) * CELL_CM), dw = distToWall(x, y);
    if (k === 3) { walls++; if (dw <= 12) near++; }
    if (k === 1) { free++; if (x < -150 || x > 250 || y < -100 || y > 300) freeBad++; }
  }
  // coverage: points every 5 cm along the true walls that have an obstacle cell (possible or sure) within one cell
  let pts = 0, seen = 0;
  for (const [x1, y1, x2, y2] of ROOM) {
    const L = Math.hypot(x2 - x1, y2 - y1);
    for (let q = 0; q <= L; q += 5) {
      const [mx, my] = toM(x1 + (x2 - x1) * q / L, y1 + (y2 - y1) * q / L);
      pts++;
      let hit = false;
      const ic = Math.floor(mx / CELL_CM) + mp.side / 2, jc = Math.floor(my / CELL_CM) + mp.side / 2;
      for (let dj = -1; dj <= 1 && !hit; dj++) for (let di = -1; di <= 1 && !hit; di++) {
        const i = ic + di, j = jc + dj;
        if (i >= 0 && j >= 0 && i < mp.side && j < mp.side && code(mp.g[j * mp.side + i]) >= 2) hit = true;
      }
      if (hit) seen++;
    }
  }
  const [ex, ey] = toW(mp.x, mp.y);
  return { coverage: seen / pts, walls, wallsNearTrue: walls ? near / walls : 0, free, freeOutside: freeBad, posErr: Math.hypot(ex - rb.x, ey - rb.y),
           headErr: wrap180(mp.th + (rotDeg || 0) - rb.h), truth: { x: rb.x, y: rb.y, h: rb.h }, est: { x: ex, y: ey, h: mp.th }, rev: mp.rev, path: mp.pathN };
}
module.exports = { Mapper, Robot, parseTele, speedCms, score, ROOM, code };
