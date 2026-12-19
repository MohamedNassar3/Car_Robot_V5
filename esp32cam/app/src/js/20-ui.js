/* ═════════ عصا القيادة (لمس/ماوس) ═════════ */
const Stick = (function () {
  const el = $('#stick'), knob = $('.knob', el), rod = $('.rod', el);
  let id = null, cx = 0, cy = 0, R = 1;
  function show(x, y) {
    const w = el.getBoundingClientRect().width, mx = w * 0.33, m = Math.hypot(x, y);
    knob.style.transform = 'translate(' + (x * mx).toFixed(1) + 'px,' + (-y * mx).toFixed(1) + 'px)';
    el.style.setProperty('--mag', m.toFixed(2));
    rod.style.opacity = m > 0.05 ? '.55' : '0';
    rod.style.width = (m * mx).toFixed(1) + 'px';
    rod.style.transform = 'rotate(' + (Math.atan2(-y, x) * 180 / Math.PI).toFixed(1) + 'deg)';
  }
  function move(e) {
    let x = (e.clientX - cx) / R, y = -(e.clientY - cy) / R;
    const m = Math.hypot(x, y);
    if (m > 1) { x /= m; y /= m; }
    show(x, y);
    Drive.update('stick', x, y);
  }
  function up(e) {
    if (e && e.pointerId !== id) return;
    if (id === null) return;
    id = null;
    el.classList.add('rest');
    show(0, 0);
    Drive.update('stick', 0, 0);
  }
  el.addEventListener('pointerdown', function (e) {
    if (id !== null || Link.state !== 'ok') return;
    id = e.pointerId;
    try { el.setPointerCapture(id); } catch (x) { /* */ }
    const r = el.getBoundingClientRect();
    cx = r.left + r.width / 2; cy = r.top + r.height / 2; R = r.width * 0.33;
    el.classList.remove('rest');
    move(e); buzz(8);
    e.preventDefault();
  });
  el.addEventListener('pointermove', function (e) { if (e.pointerId === id) { move(e); e.preventDefault(); } });
  el.addEventListener('pointerup', up);
  el.addEventListener('pointercancel', up);
  el.addEventListener('lostpointercapture', up);
  return { show: show, reset: function () { id = null; el.classList.add('rest'); show(0, 0); } };
})();

/* ═════════ تحريك الرأس: الشريط تحت الرادار الصغير ، أو السحب على الرادار نفسه نحو الزاوية المطلوبة ═════════ */
const HeadPad = (function () {
  const el = $('#head'), th = $('.thumb', el), val = $('#headVal'), cv = $('#cvMini');
  let id = null, lastUp = 0, src = null;
  const PAD = 18;
  function layout() {
    const r = el.getBoundingClientRect(), w = r.width, h = r.height;
    let xn = (90 - Head.pan) / 80; if (prefs.mirror) xn = -xn;
    th.style.left = (w / 2 + xn * (w / 2 - PAD)).toFixed(1) + 'px'; th.style.top = (h / 2).toFixed(1) + 'px';
    val.textContent = Head.pan + '°';
    el.setAttribute('aria-valuenow', Head.pan);
  }
  function angleOf(e) {
    if (src === cv) return Scope.angleAt(cv, e.clientX, e.clientY, true);
    const r = el.getBoundingClientRect();
    let xn = clamp((e.clientX - r.left - r.width / 2) / (r.width / 2 - PAD), -1, 1);
    if (prefs.mirror) xn = -xn;
    return 90 - xn * 80;
  }
  function down(e) {
    if (VIEWER || id !== null || Link.state !== 'ok' || Head.blocked()) return;   // المشاهد يرى الرادار ولا يحرّك الرأس
    id = e.pointerId; src = e.currentTarget; Head.dragging = true;
    try { src.setPointerCapture(id); } catch (x) { /* */ }
    Head.set(angleOf(e), false); layout(); e.preventDefault();
  }
  function move(e) { if (e.pointerId === id) { Head.set(angleOf(e), false); layout(); e.preventDefault(); } }
  function up(e) {
    if (e.pointerId !== id) return;
    Head.set(angleOf(e), true);
    id = null; Head.dragging = false;
    const t = now();
    if (t - lastUp < 320) Head.set(90, true);                                  // نقرتان = توسيط الرأس
    lastUp = t;
    layout();
  }
  function cancel(e) { if (e.pointerId === id) { id = null; Head.dragging = false; } }
  [el, cv].forEach(function (n) {
    n.addEventListener('pointerdown', down);
    n.addEventListener('pointermove', move);
    n.addEventListener('pointerup', up);
    n.addEventListener('pointercancel', cancel);
  });
  return { layout: layout };
})();

/* ═════════ الفيديو ═════════ */
const Video = (function () {
  const img = $('#cam'), veil = $('#veil'), vT = $('#veilT'), vP = $('#veilP'), vB = $('#veilBtn'), btn = $('#btnVideo');
  const V = { alive: false, fails: 0, t: 0, w: 0, st: '' };
  const SAY = {                                                  // حالات ستارة الفيديو: [مفتاح العنوان ، مفتاح النص ، مفتاح الزر]
    off:   ['veil.off.t', 'veil.off.p', 'video.on'],
    start: ['veil.start', '', ''],
    fail:  ['veil.fail.t', 'veil.fail.p', 'veil.retry'],
    lost:  ['veil.lost.t', 'veil.lost.p', 'veil.retry']
  };
  function paint() {
    const s = SAY[V.st];
    if (!s) return;
    vT.textContent = tr(s[0]); vP.textContent = s[1] ? tr(s[1]) : '';
    vB.textContent = s[2] ? tr(s[2]) : ''; vB.hidden = !s[2];
  }
  function say(st) { V.st = st; paint(); veil.hidden = false; }
  V.start = function () {
    clearTimeout(V.t); clearTimeout(V.w);
    V.alive = false;
    img.classList.add('off');
    V.icon();
    if (!prefs.video) { img.removeAttribute('src'); say('off'); return; }
    say('start');
    img.removeAttribute('src');
    V.t = setTimeout(function () { img.src = STREAM_URL + KS; }, 60);
    V.w = setTimeout(function () { if (!V.alive && prefs.video) say('fail'); }, 8000);
  };
  V.icon = function () {
    btn.firstElementChild.firstElementChild.setAttribute('href', prefs.video ? '#i-cam' : '#i-camoff');
    btn.setAttribute('aria-label', tr(prefs.video ? 'video.off' : 'video.on'));
  };
  I18n.hooks.push(function () { if (!veil.hidden) paint(); V.icon(); });
  V.toggle = function () { prefs.video = !prefs.video; savePrefs(); V.start(); Settings.sync(); };
  V.quality = function (q) {
    prefs.vq = q; savePrefs();
    if (VIEWER) return;                                            // الجودة تغيّر الفيديو لكل المشاهدين: للتطبيق وحده
    if (Link.state === 'ok') fetch(BASE + '/api/cam?q=' + q + KQ, { cache: 'no-store' }).catch(function () { /* الكاميرا غير متوفرة */ });
  };
  img.addEventListener('load', function () { V.alive = true; V.fails = 0; veil.hidden = true; img.classList.remove('off'); clearTimeout(V.w); });
  img.addEventListener('error', function () {
    if (!prefs.video || !img.getAttribute('src')) return;
    V.alive = false; V.fails++; img.classList.add('off');
    say('lost');
    clearTimeout(V.t);
    V.t = setTimeout(V.start, Math.min(10000, 1500 * V.fails));
  });
  vB.addEventListener('click', function () { if (!prefs.video) { prefs.video = true; savePrefs(); Settings.sync(); } V.fails = 0; V.start(); });
  btn.addEventListener('click', V.toggle);
  return V;
})();

/* ═════════ اللوحات المنزلقة ═════════ */
const Sheets = (function () {
  const S = { cur: null, pushed: false };
  const app = $('#app'), MAP = { modes: '#shModes', set: '#shSet' };          // لوحة الرادار المنفصلة أُزيلت: الرادار الصغير في شاشة القيادة يكفي
  function tabs(name) { $$('#tabs button').forEach(function (b) { b.setAttribute('aria-pressed', b.dataset.tab === name ? 'true' : 'false'); }); }
  S.open = function (name) {
    if (name === 'drive') { S.close(); return; }
    if (S.cur === name) return;
    if (S.cur) $(MAP[S.cur]).classList.remove('open');
    S.cur = name;
    $(MAP[name]).classList.add('open');
    app.dataset.sheet = name;
    tabs(name);
    if (!S.pushed) { try { history.pushState({ sheet: 1 }, ''); S.pushed = true; } catch (e) { /* */ } }
    Scope.dirty = true;
    if (name === 'modes') UI.modes();
    if (name === 'set') Settings.open();
  };
  S.close = function (fromPop) {
    if (!S.cur) return;
    $(MAP[S.cur]).classList.remove('open');
    S.cur = null;
    delete app.dataset.sheet;
    tabs('drive');
    if (S.pushed && !fromPop) { S.pushed = false; try { history.back(); } catch (e) { /* */ } }
    S.pushed = false;
  };
  window.addEventListener('popstate', function () { if (S.cur) S.close(true); });
  $$('#tabs button').forEach(function (b) { b.addEventListener('click', function () { S.open(b.dataset.tab); }); });
  $$('[data-close]').forEach(function (b) { b.addEventListener('click', function () { S.close(); }); });
  $('#scrim').addEventListener('click', function () { S.close(); });
  $('#pMode').addEventListener('click', function () { if (!VIEWER) S.open('modes'); });
  return S;
})();

/* ═════════ واجهة المستخدم: تحديث العناصر من الحالة ═════════ */
const UI = (function () {
  const U = {};
  const el = {
    app: $('#app'), tConn: $('#tConn'), tBatt: $('#tBatt'), pBatt: $('#pBatt'), fill: $('#battFill'), tMode: $('#tMode'), pMode: $('#pMode'),
    tDist: $('#tDist'), tZone: $('#tZone'), scope: $('#scopeMini'), alert: $('#alert'), estop: $('#estop'),
    qs: $$('.quick button'), head: $('#head'), stick: $('#stick'), tHead: $('#tHead')
  };
  function setText(n, s) { if (n._t !== s) { n.textContent = s; n._t = s; } }

  /* النصوص المحسوبة من الحالة: تُستدعى مع كل تحديث وعند تبديل اللغة */
  U.text = function () {
    const s = el.app.dataset.conn;
    setText(el.tConn, tr(s === 'ok' ? 'conn.ok' : s === 'lost' ? 'conn.lost' : 'conn.connecting'));
    const son = !!(T.f & FL.SONAR), d = T.d, z = son && d > 0 ? Scope.zone(d) : 'none';
    setText(el.tZone, tr(!T.n ? 'zone.none' : !son ? 'zone.offline' : d <= 0 ? 'zone.noecho' : 'zone.' + z));
    setText(el.tMode, modeShort(T.m));
    el.pMode.title = modeName(T.m);
    if (VIEWER) setText(el.tHead, T.n ? (((Math.round(T.y / 10) % 360) + 360) % 360) + '°' : '--');   // شريط المشاهد: اتجاه الروبوت
  };
  U.conn = function (s) {
    el.app.dataset.conn = s;
    U.text();
    el.stick.setAttribute('aria-disabled', s === 'ok' ? 'false' : 'true');
    U.alerts();
  };
  U.gear = function () { $$('#gear button').forEach(function (b) { b.setAttribute('aria-pressed', (+b.dataset.g === Drive.gear) ? 'true' : 'false'); }); };
  U.stickReset = function () { Stick.reset(); };
  U.flashStop = function () { el.estop.classList.add('hit'); setTimeout(function () { el.estop.classList.remove('hit'); }, 220); toast(tr('toast.stopped')); };

  U.tele = function () {
    const son = !!(T.f & FL.SONAR), d = T.d;
    const z = son && d > 0 ? Scope.zone(d) : 'none';
    setText(el.tDist, son && d > 0 ? (d >= 200 ? '200+' : String(d)) : '--');
    el.scope.dataset.zone = z;
    const v = T.v / 100;
    if (v >= 3) {
      setText(el.tBatt, v.toFixed(1) + ' V');
      el.pBatt.dataset.lv = (T.f & FL.BATT) || v < 7.0 ? 'low' : v < 7.4 ? 'mid' : 'ok';
      el.fill.setAttribute('width', (13 * clamp((v - 6.4) / 2.0, 0.08, 1)).toFixed(1));
    } else { setText(el.tBatt, '--'); el.pBatt.dataset.lv = ''; }
    U.text();
    const blocked = Head.blocked();
    el.head.setAttribute('aria-disabled', blocked ? 'true' : 'false');
    const qb = Turn.busy || !!(T.f & FL.TURN) || !!(T.f & FL.SCAN);
    if (qb !== U.qb) { U.qb = qb; el.qs.forEach(function (b) { b.disabled = qb; }); }
    if (!Head.dragging && now() - Head.last > 700 && Head.pan !== clamp(T.p, 10, 170)) { Head.pan = clamp(T.p, 10, 170); HeadPad.layout(); }   // بعد أمرنا نمنح الأردوينو وقتًا ليلحق
    if (T.m !== U.lastM) { U.lastM = T.m; U.modes(); RoomMap.mode(T.m); }  // الحالة تصل 20 مرة/ث: لا نلمس ما لم يتغير
    if (T.m === 2 && T.s !== U.lastS) {                                    // حساسات الخط في بطاقة تتبّع الخط
      U.lastS = T.s;
      if (!U.dots) U.dots = $$('#lineDots i');
      U.dots.forEach(function (d) { d.classList.toggle('on', !!(T.s & +d.dataset.s)); });
    }
    U.alerts();
    Party.update();
    Scope.dirty = true;
  };

  U.modes = function () {
    $$('#modeList .mrow').forEach(function (b) { b.setAttribute('aria-pressed', (+b.dataset.m === T.m) ? 'true' : 'false'); b.disabled = !!(b.dataset.sonar && INFO.ok && !INFO.sonar); });
    $('#danceCard').hidden = T.m !== 5;
    $('#lineCard').hidden = T.m !== 2;
    U.lastS = -1;
    $$('#danceChips button').forEach(function (b) { b.setAttribute('aria-pressed', (+b.dataset.n === prefs.dance) ? 'true' : 'false'); });
    const mb = $('#danceMusic');
    if (mb) mb.setAttribute('aria-checked', prefs.music ? 'true' : 'false');
  };

  U.radar = function () { Scope.dirty = true; };                 // نقاط المسح (زر R في لوحة المفاتيح) تُرسم على الرادار الصغير
  U.turning = function () {
    U.qb = undefined;
    el.qs.forEach(function (b) { b.disabled = Turn.busy; });
    $$('#turnChips button').forEach(function (b) { b.disabled = Turn.busy; });
  };

  /* تنبيه واحد في كل مرة بحسب الأولوية: [اللون ، مفتاح العنوان ، مفتاح الشرح] ؛ النصان يترجمان وحدهما عند تبديل اللغة */
  U.alerts = function () {
    let a = null;
    if (el.app.dataset.conn === 'lost') a = ['coral', 'al.lost.t', 'al.lost.s'];
    else if (el.app.dataset.conn === 'ok' && Link.n > 10 && !Tele.fresh(3500)) a = ['coral', 'al.nouno.t', 'al.nouno.s'];
    else if (T.f & FL.LIFT) a = ['apricot', 'al.lift.t', 'al.lift.s'];
    else if ((T.f & FL.BATT) && Tele.fresh(3500)) {
      // تحت 5.5 V ليست بطارية ضعيفة بل بلا بطارية: ما يُقاس عندها جهد كابل USB (نحو 4.7 V) ، والمحركات بلا قوة
      a = T.v > 0 && T.v < 550 ? ['coral', 'al.nobatt.t', 'al.nobatt.s'] : ['coral', 'al.batt.t', 'al.batt.s'];
    }
    else if ((T.f & FL.GUARD) && Drive.active && Drive.f > 0) a = ['apricot', 'al.guard.t', 'al.guard.s'];
    else if (el.app.dataset.conn === 'ok' && INFO.noFw) a = ['apricot', 'al.nofw.t', 'al.nofw.s'];
    const al = el.alert;
    if (!a) { if (!al.hidden) al.hidden = true; al._k = ''; return; }
    const key = a.join('|');
    if (al._k === key) return;
    al._k = key; al.hidden = false; al.dataset.k = a[0];
    al.textContent = ''; al.appendChild(tk('span', '', a[1])); al.appendChild(tk('small', '', a[2]));
  };
  I18n.hooks.push(function () { U.conn(el.app.dataset.conn); U.radar(); });
  return U;
})();

/* ═════════ تشخيص: لماذا توقفت السيارة وحدها؟ (البرنامج 2.3 والجسر 1.2) ═════════
   e في ترويسة الجسر = سبب إعادة تشغيل لوحة الكاميرا ، وإطار {"B":..} من الأردوينو = أعاد التشغيل (4 = انخفاض الجهد).
   نعرض السبب برسالة واضحة.
   أما x (مرات الإيقاف التلقائي حين يسكت الهاتف) فلا رسالة له: الانقطاعات القصيرة عادية مع شبكة بلا إنترنت ،
   والأردوينو يوقف القيادة اليدوية وحده بعد نصف ثانية بلا أوامر. العدد يظهر في الإعدادات ← معلومات الاتصال (auto-stops). */
const Notice = {
  unoBoot: function (flags) {
    if (!(T.n > 0 && Tele.fresh(2500))) return;                 // لم يكن يعمل قبلها: هذا تشغيل عادي لا عطل
    toast(tr(flags & 4 ? 'toast.unoboot.bo' : 'toast.unoboot'), 'err');
  },
  hdr: function (h) {
    if ((h.f & 8) && h.e !== undefined && Link.everOk) toast(tr(h.e === 9 || h.e === 14 ? 'toast.espboot.bo' : 'toast.espboot'), 'err');
  }
};

/* ═════════ لوحة المفاتيح ويد الألعاب ═════════ */
const Keys = (function () {
  const down = {};
  function vec() {
    let x = (down.ArrowRight || down.d ? 1 : 0) - (down.ArrowLeft || down.a ? 1 : 0);
    let y = (down.ArrowUp || down.w ? 1 : 0) - (down.ArrowDown || down.s ? 1 : 0);
    if (x && y) { x *= 0.7071; y *= 0.7071; }
    return [x, y];
  }
  window.addEventListener('keydown', function (e) {
    if (e.ctrlKey || e.metaKey || e.altKey) return;
    if (/^(INPUT|TEXTAREA|SELECT)$/.test((e.target.tagName || ''))) return;
    let k = e.key; if (k.length === 1) k = k.toLowerCase();
    if (k === ' ' || k === 'Escape') { Safety.stop(); if (Sheets.cur && k === 'Escape') Sheets.close(); e.preventDefault(); return; }
    if (VIEWER) return;                                            // المشاهد: الإيقاف وحده
    if (/^(ArrowUp|ArrowDown|ArrowLeft|ArrowRight|w|a|s|d)$/.test(k)) {
      down[k] = true; const v = vec(); Drive.update('key', v[0], v[1]); e.preventDefault(); return;
    }
    if (e.repeat) return;
    if (k === 'q') Turn.by(-90); else if (k === 'e') Turn.by(90);
    else if (k === 'h') { Head.set(90, true); HeadPad.layout(); }
    else if (k === 'r') Radar.scan();
    else if (k === '[') Drive.setGear(Drive.gear - 1); else if (k === ']') Drive.setGear(Drive.gear + 1);
    else if (/^[0-5]$/.test(k)) Modes.set(+k, k === '5' ? prefs.dance : 0);
  });
  window.addEventListener('keyup', function (e) {
    let k = e.key; if (k.length === 1) k = k.toLowerCase();
    if (down[k]) { down[k] = false; const v = vec(); Drive.update('key', v[0], v[1]); }
  });
  window.addEventListener('blur', function () { for (const k in down) down[k] = false; Drive.update('key', 0, 0); });

  /* يد الألعاب: العصا اليسرى تقود ، اليمنى تدير الرأس ، B إيقاف ، A توسيط الرأس ، LB/RB السرعة */
  const gp = { prev: [] };
  function pad(dt) {
    const pads = navigator.getGamepads ? navigator.getGamepads() : null;
    const p = pads && (pads[0] || pads[1] || pads[2] || pads[3]);
    if (!p) { if (gp.on) { gp.on = false; Drive.update('pad', 0, 0); } return; }
    gp.on = true;
    if (VIEWER) { if (p.buttons[1] && p.buttons[1].pressed && !gp.prev[1]) Safety.stop(); gp.prev[1] = !!(p.buttons[1] && p.buttons[1].pressed); return; }
    const dz = function (v) { return Math.abs(v) < 0.12 ? 0 : v; };
    Drive.update('pad', dz(p.axes[0] || 0), -dz(p.axes[1] || 0));
    const rx = dz(p.axes[2] || 0);
    if (rx && !Head.blocked() && Link.state === 'ok') { Head.set(Head.pan - rx * dt * 0.09, false); HeadPad.layout(); }
    const b = function (i) { return !!(p.buttons[i] && p.buttons[i].pressed); };
    const edge = function (i) { const r = b(i) && !gp.prev[i]; gp.prev[i] = b(i); return r; };
    if (edge(1)) Safety.stop();
    if (edge(0)) { Head.set(90, true); HeadPad.layout(); }
    if (edge(4)) Drive.setGear(Drive.gear - 1);
    if (edge(5)) Drive.setGear(Drive.gear + 1);
  }
  return { pad: pad };
})();
