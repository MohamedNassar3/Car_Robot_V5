/* ═════════ أدوات عامة ═════════ */
const $ = (s, r) => (r || document).querySelector(s);
const $$ = (s, r) => Array.prototype.slice.call((r || document).querySelectorAll(s));
const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
const now = () => performance.now();
const Q = new URLSearchParams(location.search);
const ROBOT = Q.get('robot');                                  // للتجربة من حاسوب: ?robot=192.168.4.1
const BASE = ROBOT ? 'http://' + ROBOT : '';
const STREAM_URL = Q.get('stream') || ('http://' + (ROBOT ? ROBOT.split(':')[0] : (location.hostname || '192.168.4.1')) + ':81/stream');

/* التفضيلات المحلية (تُحفظ في هذا الهاتف فقط) */
const PREF_KEY = 'nassar-car.v1';
const prefs = { pv: 2, lang: 'en', gear: 1, lefty: false, mirror: false, video: true, vq: 1, haptic: true, from: 10, to: 170, step: 10, telem: 20, dance: 0,
                kid: '', music: true, faces: false };
try { Object.assign(prefs, JSON.parse(localStorage.getItem(PREF_KEY) || '{}')); } catch (e) { /* التخزين غير متاح */ }
function savePrefs() { try { localStorage.setItem(PREF_KEY, JSON.stringify(prefs)); } catch (e) { /* لا بأس */ } }
if ((prefs.pv | 0) < 2) {                                      // تفضيلات الإصدار 2.2: القراءات صارت 20 مرة/ث ، والإمالة أُزيلت
  prefs.pv = 2; if (!(prefs.telem > 10)) prefs.telem = 20; delete prefs.tilt; savePrefs();
}
function buzz(ms) { if (prefs.haptic && navigator.vibrate) { try { navigator.vibrate(ms); } catch (e) { /* */ } } }

/* ═════════ الدور: التطبيق يقود ، والمتصفح يشاهد ═════════
   تطبيق أندرويد (1.3 وما بعده) يعطي صفحة الروبوت مفتاحه (NassarApp.appKey) ، فيقبل الروبوت أوامره.
   المتصفح بلا مفتاح «مشاهد»: الفيديو والبيانات والصور والتسجيل والوجوه وزر الإيقاف فقط ،
   والروبوت نفسه يرفض أي أمر آخر منه (bridge_core.h: viewerAllowed) ، فإخفاء الأزرار هنا للراحة لا للحماية. */
const APP_KEY = (function () {
  let k = '';
  try { if (window.NassarApp && typeof NassarApp.appKey === 'function') k = String(NassarApp.appKey() || ''); } catch (e) { /* تطبيق أقدم */ }
  if (!k) k = Q.get('key') || '';                               // للتجربة من حاسوب
  return /^[0-9a-f]{32}$/.test(k) ? k : '';
})();
const VIEWER = !APP_KEY;
const KQ = APP_KEY ? '&k=' + APP_KEY : '';                       // يُلحق بطلبات التطبيق التي تغيّر شيئًا في الروبوت
const KS = APP_KEY ? '?k=' + APP_KEY : '';                       // ومع بث الفيديو: مكان التطبيق محجوز ولو سبقته المتصفحات
const VIEW_OK = /^\{(?:"H":"[A-Za-z0-9]*",)?"N":(?:100|101|19|12)(?:,"D1":-?\d+)?\}$/;   // ما يقبله الروبوت من المشاهد

function toast(msg, kind) {
  const t = $('#toast');
  t.textContent = msg; t.dataset.k = kind || '';
  t.classList.add('on');
  clearTimeout(toast.t);
  toast.t = setTimeout(function () { t.classList.remove('on'); }, 2800);
}

/* ═════════ حالة الروبوت (من الأردوينو) ═════════ */
const T = { m: 0, d: 0, v: 0, y: 0, s: 0, p: 90, f: 0, a: 0, b: 0, g: 0, h: 0, k: -1, j: 0, at: 0, n: 0 };   // آخر إطار حالة (g/h: حدّا الحارس الآن)
const G = { stop: 15, slow: 40 };                                                      // حدود الحارس: من إطار الحالة (g/h) وتتغير مع السرعة ، وإلا من المعاملين 3/4
const INFO = { ok: false, name: '', ver: '', proto: 0, gyro: 0, sonar: 0, drops: 0 };
const FL = { LIFT: 1, BATT: 2, GUARD: 4, GYRO: 8, SONAR: 16, TURN: 32, SCAN: 64, GON: 128 };

/* ═════════ طبقة النقل: HTTP polling نحو /api/x ═════════
   كل طلب: POST /api/x?s=<مؤشر> والجسم = أوامر {...} ؛ الردّ: سطر ترويسة {"q","f","a"} ثم إطارات الأردوينو (إطار في كل سطر).
   أعلام f: 1 ضياع إطارات ، 2 امتلأ الطابور ، 4 بايتات سيئة ، 8 أُعيد تشغيل ESP32 ، 16 توجد إطارات أخرى */
const Link = (function () {
  const L = { state: 'connecting', everOk: false, since: 0, fails: 0, warm: true, hdr: null, ver: '', n: 0, rtt: 0,
              gaps: 0, txfull: 0, bad: 0, resets: 0, denied: 0, onFrame: null, onState: null, onReset: null, onHdr: null, onDenied: null,
              driveFrame: null, hot: null };
  const q = [];
  let busy = false, timer = 0, paused = false, lastOk = 0;

  L.push = function (f, front, must) {
    if (VIEWER && !VIEW_OK.test(f)) return;                     // المشاهد لا يرسل إلا الإيقاف والقراءة
    const e = { f: f, must: !!must };
    if (front) q.unshift(e); else q.push(e);
    L.kick();
  };
  L.clearQueue = function (keepMust) {
    for (let i = q.length - 1; i >= 0; i--) if (!(keepMust && q[i].must)) q.splice(i, 1);
  };
  L.kick = function () {
    if (busy || paused) return;
    clearTimeout(timer);
    timer = setTimeout(poll, 0);
  };
  L.pause = function () { paused = true; clearTimeout(timer); timer = 0; };
  L.resume = function () { if (!paused) return; paused = false; L.warm = true; L.kick(); };
  L.start = function () { L.kick(); };

  function take() {
    let body = '', n = 0;
    const taken = [];
    const h = !VIEWER && L.headFrame ? L.headFrame() : null;  // أحدث زاوية للرأس: لا تنتظر في الطابور
    const d = !VIEWER && L.driveFrame ? L.driveFrame() : null;   // أحدث أمر قيادة يأتي أخيرًا (بعد أي أمر إيقاف)
    const room = 250 - (h ? h.length : 0) - (d ? d.length : 0);   // الجسم كله أقل من 256 بايت (حدّ ESP32)
    while (q.length && n < 4 && body.length + q[0].f.length <= room) {
      const e = q.shift();
      body += e.f; n++; taken.push(e);
    }
    if (h) body += h;
    if (d) body += d;
    return { body: body, taken: taken };
  }

  function setState(s) {
    if (s === L.state) return;
    const prev = L.state;
    L.state = s;
    if (s === 'ok') L.everOk = true;
    if (L.onState) L.onState(s, prev);
  }

  function ingest(txt) {
    const nl = txt.indexOf('\n');
    const h = JSON.parse(nl < 0 ? txt : txt.slice(0, nl));
    L.hdr = h;
    if (h.v) L.ver = h.v;
    const fl = h.f | 0;
    if (fl & 8) { L.resets++; L.warm = true; if (L.onReset) L.onReset(); }
    if (fl & 1) L.gaps++;
    if (fl & 2) L.txfull++;
    if (fl & 4) L.bad++;
    if (fl & 32) { L.denied++; if (L.onDenied) L.onDenied(); }  // الجسر 1.4: أوامر رُفضت لأن المفتاح غائب أو خاطئ
    if (L.onHdr) L.onHdr(h);                                    // الجسر 1.2: عدد مرات الإيقاف التلقائي وسببه ، وسبب إعادة تشغيل اللوحة
    L.since = h.q >>> 0;
    const more = !!(fl & 16);
    if (L.warm) { if (!more) L.warm = false; return more; }     // إطارات الذاكرة القديمة قبل اتصالنا: نتجاهلها
    if (nl >= 0) {
      const lines = txt.slice(nl + 1).split('\n');
      for (let i = 0; i < lines.length; i++) {
        if (!lines[i]) continue;
        try { L.onFrame(lines[i]); } catch (e) { if (window.console) console.error(e); }
      }
    }
    return more;
  }

  async function poll() {
    timer = 0;
    if (busy || paused) return;
    busy = true;
    const pk = take();
    const ctl = new AbortController();
    const kill = setTimeout(function () { ctl.abort(); }, 1500);
    const t0 = now();
    let ok = false, more = false;
    try {
      const r = await fetch(BASE + '/api/x?s=' + L.since + KQ, { method: 'POST', body: pk.body, signal: ctl.signal, cache: 'no-store' });
      if (!r.ok) throw new Error('http ' + r.status);
      const txt = await r.text();
      more = ingest(txt);
      ok = true;
    } catch (e) { /* يُعالَج أدناه */ }
    clearTimeout(kill);
    busy = false;
    const t1 = now();
    if (ok) {
      L.rtt = t1 - t0; L.fails = 0; lastOk = t1; L.n++;
      setState('ok');
    } else {
      L.fails++;
      for (let i = pk.taken.length - 1; i >= 0; i--) if (pk.taken[i].must) q.unshift(pk.taken[i]);   // لا يضيع أمر الإيقاف
      if (L.fails >= 3 || (lastOk && t1 - lastOk > 1800)) setState(L.everOk ? 'lost' : 'connecting');
    }
    if (paused) return;
    let gap;
    if (!ok) gap = L.fails < 3 ? 250 : 600;
    else if (more) gap = 0;
    else if (q.length || (L.headWaiting && L.headWaiting())) gap = 25;
    else gap = (L.hot && L.hot()) ? 50 : 80;                    // القراءة تصل خلال ~0.1 ث (كانت 100/200 مع رابط 9600)
    clearTimeout(timer);
    timer = setTimeout(poll, Math.max(0, gap - (now() - t0)));
  }
  return L;
})();

/* ═════════ الأوامر ذات الرد: وعد لكل أمر ═════════ */
function mkErr(code) {                                          // code: 1..8 من الأردوينو أو 'timeout' ← مفاتيح err.1 … err.8 و err.timeout
  const key = 'err.' + code;
  const e = new Error(hasTr(key) ? tr(key) : tr('err.n', code));
  e.code = code; e.msg = e.message;
  return e;
}
const Cmd = (function () {
  const C = {};
  const pending = new Map();
  let n = 0;
  function build(tag, N, a) {
    let s = '{"H":"' + tag + '","N":' + N;
    if (a) {
      if (a.D1 !== undefined) s += ',"D1":' + Math.round(a.D1);
      if (a.D2 !== undefined) s += ',"D2":' + Math.round(a.D2);
      if (a.D3 !== undefined) s += ',"D3":' + Math.round(a.D3);
      if (a.T !== undefined) s += ',"T":' + Math.round(a.T);
    }
    return s + '}';
  }
  function go(e) {
    e.tries++;
    Link.push(e.frame, false, false);
    clearTimeout(e.t);
    e.t = setTimeout(function () {
      if (pending.get(e.tag) !== e) return;
      if (e.tries < e.max && Link.state === 'ok') go(e);
      else { pending.delete(e.tag); e.rej(mkErr('timeout')); }
    }, e.ms);
  }
  /* N = رقم الأمر ، a = {D1,D2,D3,T} ، o = {tries: عدد المحاولات (1 لما لا يصح تكراره), timeout: مللي ثانية للمحاولة} */
  C.send = function (N, a, o) {
    o = o || {};
    const tag = 'c' + (++n).toString(36);
    const frame = build(tag, N, a);
    if (VIEWER && !VIEW_OK.test(frame)) return Promise.reject(mkErr('view'));   // لا ننتظر ردًّا لن يأتي
    return new Promise(function (res, rej) {
      const e = { tag: tag, frame: frame, res: res, rej: rej, tries: 0, max: o.tries || 3, ms: o.timeout || 1500, t: 0 };
      pending.set(tag, e);
      go(e);
    });
  };
  /* رد وصل من الأردوينو: val نص ('ok' ، 'err2') أو رقم أو كائن معلومات */
  C.settle = function (tag, val) {
    const e = pending.get(tag);
    if (!e) return;
    pending.delete(tag);
    clearTimeout(e.t);
    if (typeof val === 'string' && /^err\d+$/.test(val)) e.rej(mkErr(parseInt(val.slice(3), 10)));
    else e.res(val);
  };
  C.cancelAll = function (why) {
    pending.forEach(function (e) { clearTimeout(e.t); e.rej(mkErr(why || 5)); });
    pending.clear();
  };
  C.count = function () { return pending.size; };
  return C;
})();

/* توزيع الإطارات القادمة من الأردوينو */
Link.onFrame = function (f) {
  if (f.charCodeAt(1) === 34) {                                  // إطار JSON ← {"...
    let o;
    try { o = JSON.parse(f); } catch (e) { return; }
    if (o.H !== undefined) { Cmd.settle(o.H, o); return; }       // ردّ معلومات الجهاز
    if (o.m !== undefined) { Tele.update(o); return; }           // إطار الحالة
    if (o.A !== undefined) { Radar.point(o.A, o.C); return; }    // نقطة مسح
    if (o.B !== undefined) { Notice.unoBoot(o.B | 0); return; }  // الأردوينو أعاد التشغيل (البرنامج 2.3)
    return;
  }
  const m = /^\{([A-Za-z0-9]{1,8})_(-?[A-Za-z0-9]+)\}$/.exec(f);   // {tag_ok} ، {tag_err2} ، {tag_55}
  if (m) Cmd.settle(m[1], /^-?\d+$/.test(m[2]) ? parseInt(m[2], 10) : m[2]);
};

/* إطار الحالة الدوري */
const Tele = {
  update: function (o) {
    T.m = o.m | 0; T.d = o.d | 0; T.v = o.v | 0; T.y = o.y | 0; T.s = o.s | 0; T.p = o.p | 0; T.f = o.f | 0; T.a = o.a | 0; T.b = o.b | 0;
    T.g = o.g | 0; T.h = o.h | 0;
    T.k = o.k === undefined ? -1 : o.k | 0; T.j = o.j | 0;       // الرقص: زمنه (بوحدات 8ms) ومقطعه الجاري
    if (T.g > 0) {                                               // البرنامج 2.1: الحارس الديناميكي يرسل حدّيه الحاليين حسب السرعة
      const st = T.g, sl = T.h > T.g ? T.h : T.g + 5;
      if (st !== G.stop || sl !== G.slow) { G.stop = st; G.slow = sl; Scope.dirty = true; }
    }
    T.at = now(); T.n++;
    UI.tele();
  },
  fresh: function (ms) { return T.at > 0 && now() - T.at < (ms || 1800); }
};

/* ═════════ القيادة: عصا + لوحة مفاتيح + يد ألعاب ═════════ */
const Drive = (function () {
  const D = { active: false, f: 0, t: 0, zero: 0, gear: clamp(prefs.gear | 0, 0, 2), src: { stick: [0, 0], key: [0, 0], pad: [0, 0] } };
  const GEAR = [0.42, 0.72, 1];
  function expo(v) { return (v < 0 ? -1 : 1) * Math.pow(Math.abs(v), 1.35); }
  function best() {
    let b = [0, 0], bm = 0;
    for (const k in D.src) { const v = D.src[k], m = Math.hypot(v[0], v[1]); if (m > bm) { bm = m; b = v; } }
    return b;
  }
  D.update = function (name, x, y) {
    D.src[name] = [x, y];
    const e = best();
    let x1 = e[0], y1 = e[1], f = 0, t = 0;
    const mag = Math.hypot(x1, y1);
    if (mag > 0.08) {                                           // نطاق ميت 8%
      const k = Math.min(1, (mag - 0.08) / 0.92) / mag;
      x1 *= k; y1 *= k;
      f = Math.round(expo(y1) * GEAR[D.gear] * 255);
      t = Math.round(expo(x1) * GEAR[D.gear] * 255);
    }
    const was = D.active;
    D.f = f; D.t = t; D.active = (f !== 0 || t !== 0);
    if (D.active) { D.zero = 0; D.at = now(); if (!was) Link.kick(); }   // بعدها تحمل دورة الاتصال العادية آخر قيمة
    else if (was) { D.zero = 3; Link.kick(); }                  // ثلاثة أصفار تضمن الوصول
  };
  D.release = function () {
    const was = D.active;
    for (const k in D.src) D.src[k] = [0, 0];
    D.f = D.t = 0; D.active = false;
    if (was) D.zero = 3;
    UI.stickReset();
  };
  D.setGear = function (g) { D.gear = clamp(g, 0, 2); prefs.gear = D.gear; savePrefs(); UI.gear(); D.update('stick', D.src.stick[0], D.src.stick[1]); };
  Link.driveFrame = function () {
    if (D.active) return '{"N":10,"D1":' + D.f + ',"D2":' + D.t + '}';
    if (D.zero > 0) { D.zero--; return '{"N":10,"D1":0,"D2":0}'; }
    return null;
  };
  Link.hot = function () { return D.active || D.zero > 0; };
  return D;
})();

/* إيقاف طارئ (زر «إيقاف»): يلغي كل شيء ومنه الأوضاع الذاتية ، ويكرر الأمر ثلاثًا */
const Safety = {
  stop: function (quiet) {
    Drive.release();
    Drive.zero = 0;
    Link.clearQueue(true);
    Link.push('{"N":100}', true, true);
    setTimeout(function () { Link.push('{"N":100}', true, false); }, 150);
    setTimeout(function () { Link.push('{"N":100}', true, false); }, 450);
    if (!quiet) { buzz(60); UI.flashStop(); }
  },
  /* إيقاف لطيف حين يغيب التطبيق (الشاشة تُطفأ أو تطبيق آخر): القيادة اليدوية والمهام تتوقف ، والأوضاع الذاتية (رقص ، تجنّب…) تكمل.
     الجسر يفعل الشيء نفسه وحده إن سكت التطبيق ثانيتين (البرنامج 2.3: الأمر 101) */
  soft: function () {
    if (VIEWER) return;                                          // مشاهد أخفى صفحته: لا يوقف قيادة التطبيق
    Drive.release();
    Drive.zero = 0;
    Link.clearQueue(true);
    Link.push('{"N":101}', true, true);
  }
};

/* الرأس (السونار + الكاميرا): زاوية 10..170 ، 90 للأمام ، الأصغر = يمين الروبوت
   أثناء السحب تركب أحدث زاويةٍ الطلبَ التالي نحو الروبوت (مثل عصا القيادة): بلا انتظار ثابت وبلا طابور يتراكم.
   وعند رفع الإصبع (final) أمر واحد مؤكَّد بردّ */
const Head = {
  pan: 90, last: 0, want: -1, dragging: false,
  blocked: function () { return !!(T.f & FL.SCAN) || T.m === 3 || T.m === 4; },
  set: function (pan, final) {
    Head.pan = clamp(Math.round(pan), 10, 170);
    Head.last = now();
    Scope.dirty = true;
    if (final) {
      Head.want = -1;
      Cmd.send(15, { D1: Head.pan }, { tries: 2 }).catch(function (e) { if (e.code === 2) toast(tr('head.busy'), 'err'); });
      return;
    }
    if (Head.pan === Head.want) return;                                // هذه الزاوية في الطريق أصلًا
    Head.want = Head.pan;
    Link.kick();
  }
};
Link.headFrame = function () {
  if (Head.want < 0) return null;
  const f = '{"N":15,"D1":' + Head.want + '}';
  Head.want = -1;
  return f;
};
Link.headWaiting = function () { return Head.want >= 0; };
