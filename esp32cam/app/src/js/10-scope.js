/* ═════════ السونار: المروحة التي تعرض ما يراه الرأس ═════════
   الروبوت أسفل المنتصف. الزاوية 90 = أمام ، الأصغر = يمين ، الأكبر = يسار. المدى المعروض 200 سم (حدّ السونار). */
const Scope = (function () {
  const S = { disp: 90, trail: [], dirty: true, lastBlip: null, ptsAt: 0 };
  const RANGE = 200;
  const COL = { free: '111,227,193', slow: '255,184,107', stop: '255,100,119', none: '123,111,152' };
  const LILAC = '184,164,255';

  S.zone = function (cm) { return !cm ? 'none' : cm <= G.stop ? 'stop' : cm <= G.slow ? 'slow' : 'free'; };

  function fit(cv) {
    const r = cv.getBoundingClientRect(), d = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(1, Math.round(r.width)), h = Math.max(1, Math.round(r.height));
    if (cv._w !== w || cv._h !== h || cv._d !== d) { cv.width = Math.round(w * d); cv.height = Math.round(h * d); cv._w = w; cv._h = h; cv._d = d; }
  }
  S.geo = function (cv, full) {
    const W = cv._w, H = cv._h, px = full ? 34 : 8, pt = full ? 22 : 8, pb = full ? 24 : 10;
    const cy = H - pb;
    return { W: W, H: H, cx: W / 2, cy: cy, R: Math.max(10, Math.min(W / 2 - px, cy - pt)) };
  };
  /* زاوية الرأس المقابلة لنقطة لمس على اللوحة (أو null إن كانت تحت خط الأساس).
     loose: للسحب على الرادار الصغير — لا يُرفض أي موضع ، وما تحت خط الأساس يعني أقصى اليمين أو اليسار */
  S.angleAt = function (cv, x, y, loose) {
    const r = cv.getBoundingClientRect(), g = S.geo(cv, cv.id !== 'cvMini');
    const dx = x - r.left - g.cx, dy = g.cy - (y - r.top);
    if (dy < -6 && !loose) return null;
    let a = Math.atan2(Math.max(dy, 0), dx) * 180 / Math.PI;
    if (prefs.mirror) a = 180 - a;
    return clamp(Math.round(a), 10, 170);
  };

  S.tick = function (dt) {
    const target = (Head.dragging || now() - Head.last < 700) ? Head.pan : T.p;
    const diff = target - S.disp;
    if (Math.abs(diff) > 0.05) { S.disp += diff * Math.min(1, dt / 80); S.dirty = true; } else if (diff) { S.disp = target; S.dirty = true; }
    const t = now();
    // أثر الأصداء: كلما تحرك الرأس أو تغيّرت المسافة نترك نقطة تخفت
    if (T.d > 0 && Tele.fresh(1200)) {
      const lb = S.lastBlip;
      if (!lb || Math.abs(lb.a - S.disp) > 1.2 || Math.abs(lb.c - T.d) > 3) {
        S.lastBlip = { a: S.disp, c: T.d, t: t };
        S.trail.push(S.lastBlip);
        if (S.trail.length > 16) S.trail.shift();
      }
    }
    if (S.trail.length) S.dirty = true;
    if (Radar.pts.length && t - S.ptsAt > 500) { S.ptsAt = t; S.dirty = true; }       // تخفّت النقاط القديمة ببطء
  };

  S.draw = function (cv, full) {
    fit(cv);
    const g = cv.getContext('2d'), d = cv._d, geo = S.geo(cv, full), cx = geo.cx, cy = geo.cy, R = geo.R;
    g.setTransform(d, 0, 0, d, 0, 0);
    g.clearRect(0, 0, geo.W, geo.H);
    const rad = function (a) { return (prefs.mirror ? 180 - a : a) * Math.PI / 180; };
    const rr = function (c) { return clamp(c, 0, RANGE) / RANGE * R; };
    const P = function (a, c) { const t = rad(a), r = rr(c); return [cx + r * Math.cos(t), cy - r * Math.sin(t)]; };
    function wedge(r, a1, a2, fill) {
      g.beginPath(); g.moveTo(cx, cy); g.arc(cx, cy, r, -a2 * Math.PI / 180, -a1 * Math.PI / 180); g.closePath();
      g.fillStyle = fill; g.fill();
    }
    const t = now();

    // مناطق الحارس: تعمل فقط ورأس الروبوت ضمن 90±25 درجة
    wedge(rr(G.slow), 65, 115, 'rgba(' + COL.slow + ',.10)');
    wedge(rr(G.stop), 65, 115, 'rgba(' + COL.stop + ',.17)');

    // حلقات المدى وخطوط الزوايا
    g.lineWidth = 1;
    g.strokeStyle = 'rgba(' + LILAC + ',.16)';
    [50, 100, 150, 200].forEach(function (c) { g.beginPath(); g.arc(cx, cy, rr(c), Math.PI, 2 * Math.PI); g.stroke(); });
    g.beginPath(); g.moveTo(cx - R, cy); g.lineTo(cx + R, cy); g.stroke();
    g.strokeStyle = 'rgba(' + LILAC + ',.10)';
    [30, 60, 90, 120, 150].forEach(function (a) { const p = P(a, RANGE); g.beginPath(); g.moveTo(cx, cy); g.lineTo(p[0], p[1]); g.stroke(); });
    if (full) {
      if (!S.font) S.font = getComputedStyle(document.body).fontFamily;
      g.font = '600 11px ' + S.font;
      g.fillStyle = 'rgba(168,156,194,.9)'; g.textAlign = 'center'; g.textBaseline = 'alphabetic';
      [50, 100, 150, 200].forEach(function (c) { g.fillText(c, cx - rr(c) + (c === 200 ? 8 : 0), cy + 15); });
      g.textBaseline = 'middle';
      [30, 60, 90, 120, 150].forEach(function (a) {
        const th = rad(a); g.fillText(Radar.dirText(a), cx + (R + 17) * Math.cos(th), cy - (R + 14) * Math.sin(th));
      });
    }

    // محيط المسح: شكل الفراغ أمام الروبوت
    const pts = Radar.pts.filter(function (p) { return p.c > 0; }).sort(function (a, b) { return a.a - b.a; });
    if (pts.length > 1) {
      g.beginPath(); g.moveTo(cx, cy);
      pts.forEach(function (p) { const q = P(p.a, p.c); g.lineTo(q[0], q[1]); });
      g.closePath();
      g.fillStyle = 'rgba(' + COL.free + ',.10)'; g.fill();
      g.lineWidth = full ? 1.5 : 1; g.strokeStyle = 'rgba(' + COL.free + ',.55)'; g.stroke();
    }
    Radar.pts.forEach(function (p) {
      const age = (t - p.t) / 1000, al = clamp(1 - (age - 20) / 25, .3, 1);
      if (p.c <= 0) { const q = P(p.a, 6); g.beginPath(); g.arc(q[0], q[1], full ? 2.5 : 1.8, 0, 7); g.strokeStyle = 'rgba(' + COL.none + ',' + al + ')'; g.stroke(); return; }
      const q = P(p.a, p.c);
      g.beginPath(); g.arc(q[0], q[1], full ? 3.4 : 2.2, 0, 7); g.fillStyle = 'rgba(' + COL[S.zone(p.c)] + ',' + al + ')'; g.fill();
    });

    // أثر الأصداء
    S.trail = S.trail.filter(function (e) { return t - e.t < 2600; });
    S.trail.forEach(function (e) {
      const q = P(e.a, e.c), al = 1 - (t - e.t) / 2600;
      g.beginPath(); g.arc(q[0], q[1], full ? 3.2 : 2.2, 0, 7); g.fillStyle = 'rgba(' + COL[S.zone(e.c)] + ',' + (al * .55) + ')'; g.fill();
    });

    // إبرة الرأس
    const a = S.disp, np = P(a, RANGE);
    wedge(R, a - 2.5, a + 2.5, 'rgba(' + LILAC + ',.10)');
    g.save();
    g.shadowColor = 'rgba(' + LILAC + ',.9)'; g.shadowBlur = full ? 10 : 6;
    g.lineWidth = full ? 2 : 1.6; g.strokeStyle = 'rgba(' + LILAC + ',.95)';
    g.beginPath(); g.moveTo(cx, cy); g.lineTo(np[0], np[1]); g.stroke();
    g.restore();

    // القراءة الحية
    if (T.d > 0 && Tele.fresh(1500)) {
      const q = P(a, T.d), z = S.zone(T.d);
      g.save(); g.shadowColor = 'rgba(' + COL[z] + ',.95)'; g.shadowBlur = 12;
      g.beginPath(); g.arc(q[0], q[1], full ? 6 : 4.5, 0, 7); g.fillStyle = 'rgb(' + COL[z] + ')'; g.fill(); g.restore();
    }

    // الروبوت
    const w = full ? 11 : 7;
    g.fillStyle = '#f2ecfb';
    g.beginPath(); g.moveTo(cx, cy - w * .9); g.lineTo(cx + w, cy + w * .55); g.lineTo(cx - w, cy + w * .55); g.closePath(); g.fill();
  };

  /* شاشة الاتصال: السونار يمسح ثم «يثبّت» عند أول رد */
  S.drawBoot = function (cv, lockedAt) {
    fit(cv);
    const g = cv.getContext('2d'), d = cv._d, W = cv._w, H = cv._h, cx = W / 2, cy = H - 14, R = Math.min(W / 2 - 10, cy - 8), t = now();
    g.setTransform(d, 0, 0, d, 0, 0); g.clearRect(0, 0, W, H);
    g.lineWidth = 1; g.strokeStyle = 'rgba(' + LILAC + ',.2)';
    [.25, .5, .75, 1].forEach(function (k) { g.beginPath(); g.arc(cx, cy, R * k, Math.PI, 2 * Math.PI); g.stroke(); });
    g.beginPath(); g.moveTo(cx - R, cy); g.lineTo(cx + R, cy); g.stroke();
    let a;
    if (lockedAt) { a = 90; } else { a = 90 + 78 * Math.sin(t / 520); }
    const th = a * Math.PI / 180;
    for (let i = 1; i <= 14; i++) {                                // ذيل خافت خلف الإبرة
      const a2 = th - Math.sign(Math.cos(t / 520)) * i * 0.035;
      g.strokeStyle = 'rgba(' + LILAC + ',' + (0.30 * (1 - i / 14)) + ')'; g.lineWidth = 3;
      g.beginPath(); g.moveTo(cx, cy); g.lineTo(cx + R * Math.cos(a2), cy - R * Math.sin(a2)); g.stroke();
    }
    g.save(); g.shadowColor = 'rgba(' + LILAC + ',.9)'; g.shadowBlur = 10; g.strokeStyle = 'rgb(' + LILAC + ')'; g.lineWidth = 2.4;
    g.beginPath(); g.moveTo(cx, cy); g.lineTo(cx + R * Math.cos(th), cy - R * Math.sin(th)); g.stroke(); g.restore();
    if (lockedAt) {                                                // نبضة التثبيت
      const k = clamp((t - lockedAt) / 500, 0, 1);
      g.strokeStyle = 'rgba(' + COL.free + ',' + (1 - k) + ')'; g.lineWidth = 3;
      g.beginPath(); g.arc(cx, cy, R * k, Math.PI, 2 * Math.PI); g.stroke();
    }
    g.fillStyle = '#f2ecfb';
    g.beginPath(); g.moveTo(cx, cy - 9); g.lineTo(cx + 10, cy + 5); g.lineTo(cx - 10, cy + 5); g.closePath(); g.fill();
  };
  I18n.hooks.push(function () { S.font = null; S.dirty = true; });      // خط اللغة الجديدة وتسميات الزوايا بلغتها
  return S;
})();

/* ═════════ المسح الراداري ═════════ */
const Radar = {
  pts: [], busy: false, last: 0,
  point: function (a, c) {
    const t = now();
    if (!Radar.busy && t - Radar.last > 2500) Radar.pts = [];     // مسح بدأ من مكان آخر (مثلًا ريموت)
    Radar.last = t;
    Radar.pts.push({ a: a, c: c, t: t });
    Scope.dirty = true; UI.radar();
  },
  /* أقرب جسم وأوسع اتجاه (يُمهَّد بالجيران كي لا تخدعنا قراءة شاذة) */
  stats: function () {
    const v = Radar.pts.filter(function (p) { return p.c > 0; }).sort(function (a, b) { return a.a - b.a; });
    if (!v.length) return null;
    let near = v[0], wide = null, best = -1;
    v.forEach(function (p, i) {
      if (p.c < near.c) near = p;
      const l = v[i - 1] ? v[i - 1].c : p.c, r = v[i + 1] ? v[i + 1].c : p.c, s = (l + 2 * p.c + r) / 4;
      if (s > best + 0.01 || (Math.abs(s - best) <= 0.01 && wide && Math.abs(p.a - 90) < Math.abs(wide.a - 90))) { best = s; wide = p; }
    });
    return { near: near, wide: wide };
  },
  dirText: function (a) { return Math.abs(a - 90) < 5 ? tr('dir.ahead') : a < 90 ? tr('dir.r', 90 - a) : tr('dir.l', a - 90); },
  scan: async function () {
    if (Radar.busy) return;
    Radar.busy = true; Radar.pts = []; Radar.last = now(); Scope.dirty = true; UI.radar();
    try { await Cmd.send(14, { D1: prefs.from, D2: prefs.to, D3: prefs.step }, { tries: 1, timeout: 30000 }); }
    catch (e) { toast(e.msg, 'err'); }
    Radar.busy = false; UI.radar();
  }
};

/* ═════════ استدارة بالجيرو (+ يمين) ═════════ */
const Turn = {
  busy: false,
  by: async function (deg) {
    if (Turn.busy) return;
    Turn.busy = true; UI.turning();
    const ms = Math.round(2500 + Math.abs(deg) * 25);
    try { await Cmd.send(13, { D1: deg, D2: 0, T: ms }, { tries: 1, timeout: ms + 2500 }); Party.cheer(); }   // هتاف من الهاتف فقط ، بلا رسالة (رغبة المستخدم) ؛ والصوت المطفأ يعني صمتًا
    catch (e) { toast(e.msg, 'err'); }
    Turn.busy = false; UI.turning();
  }
};

/* ═════════ الأوضاع والإضاءة ═════════ */
const MODES = [                                                  // ترتيب العرض ؛ الاسم والوصف من القاموس: mode.<رقم>.n / .d
  { m: 1, ic: 'i-drive' },
  { m: 0, ic: 'i-idle' },
  { m: 2, ic: 'i-line' },
  { m: 3, ic: 'i-avoid', sonar: true },
  { m: 4, ic: 'i-follow', sonar: true },
  { m: 5, ic: 'i-dance' }
];
function modeName(m) { return hasTr('mode.' + m + '.n') ? tr('mode.' + m + '.n') : '—'; }
function modeShort(m) { return hasTr('mode.' + m + '.s') ? tr('mode.' + m + '.s') : '—'; }     // للشارة العلوية الضيقة
const Modes = {
  set: async function (m, arg) {
    if (m === 5) Party.unlock();                                  // الموسيقى تحتاج لمسة المستخدم نفسها لتبدأ (سياسة المتصفحات)
    try { await Cmd.send(11, { D1: m, D2: arg || 0 }, { tries: 2 }); Link.push('{"N":19}'); }
    catch (e) { toast(e.msg, 'err'); }
  }
};
const Led = {
  set: function (r, g, b) { Cmd.send(17, { D1: r, D2: g, D3: b }, { tries: 2 }).catch(function (e) { toast(e.msg, 'err'); }); },
  auto: function () { Cmd.send(17, { D1: -1 }, { tries: 2 }).catch(function (e) { toast(e.msg, 'err'); }); }
};
