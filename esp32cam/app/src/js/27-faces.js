/* ═════════ الوجوه: لوحة الكاميرا تكشف الوجوه في الفيديو وتتعرّف على أطفال العائلة من صورهم ═════════
   كل العمل على الروبوت نفسه (face_glue.cpp): لا تخرج صورة ولا بصمة وجه منه. هنا فقط نسأل GET /api/face
   كل ربع ثانية تقريبًا ما دام الزر مفعّلًا والفيديو يعمل ، ونرسم فوق الفيديو مربعًا حول كل وجه واسم صاحبه.
   سكوت الأسئلة 3 ثوانٍ يوقف الذكاء على اللوحة فلا يستهلك شيئًا. الزر يظهر فقط إن كانت اللوحة تدعمه (S3).
   الرد: {"st":"run","w":800,"h":600,"seq":7,"age":180,"faces":[[x0,y0,x1,y1,score,"kid",sim]],"kids":[["k1",1]]}
   kid: معرّف الطفل ، "?" وجه غير معروف ، "" لم يُفحص بعد أو بعيد. حالة الطفل: 1 تعلّمه ، 0 لا وجه في صورته ، -1 صورة تالفة */
const Faces = (function () {
  const cv = $('#cvFace'), btn = $('#btnFace'), msg = $('#faceMsg'), img = $('#cam');
  const COVERS = ['.hud', '.vtools', '#mapBox', '#faceMsg', '#viewBar'];          // عناصر فوق الفيديو: لا نكتب اسمًا تحتها
  const F = { ok: false, checked: false, on: false, busy: false, t: 0, st: 'off', w: 0, h: 0, seq: -1, faces: [], at: 0,
              kids: [], kidsKey: '', seen: {}, dirty: false, shown: false, font: null, fails: 0, lastWant: false };
  const STALE = 1500, FADE = 500;                               // مربعات أقدم من هذا تتلاشى ثم تختفي
  const HOLD = 3000;                                            // والاسم يبقى مقروءًا هذه المدة بعد آخر مرة عُرف فيها صاحبه
  const VIEW_DEG = 62;                                          // عرض رؤية الكاميرا تقريبًا (درجة)
  F.view = [];                                                  // المعروض: { f: الوجه ، id: الاسم المعروض ، at: آخر تعرّف ، seen: آخر ظهور ، dir: اتجاه الكاميرا عنده }
  F.asked = {};                                                 // كم مرة سألنا عن اسم طفل مجهول
  F.dirs = [];                                                  // اتجاه الكاميرا في الثانية الأخيرة: [الوقت ، الدرجة]

  /* ── هل تدعم اللوحة الذكاء؟ مرة في كل اتصال ── */
  async function check() {
    if (F.checked) return;
    F.checked = true;
    let ok = false;
    try {
      const r = await fetch(BASE + '/api/face?peek=1', { cache: 'no-store' });
      ok = r.ok;
      if (ok) take(await r.json());
      else if (r.status !== 404) throw new Error();
    } catch (e) { F.checked = false; setTimeout(function () { if (Link.state === 'ok') check(); }, 3000); return; }   // ضاع السؤال في زحام: نعيده
    F.ok = ok;
    btn.hidden = !ok;
    if (ok && prefs.faces) F.show(true);
    texts();
  }

  /* ── المشاهد يتبع التطبيق: متى ظهرت الوجوه على الجوال ظهرت على الحاسوب أيضًا ، ومتى أُخفيت هناك اختفت هنا ──
     يقرأ فقط (peek) فلا يُبقي الذكاء يعمل. وضغطة زر الوجوه في المتصفح نفسه تلغي التبعية: اختيار صاحبه أولى. */
  F.follow = false;
  if (VIEWER) setInterval(async function () {
    if (F.on || !F.ok || prefs.faceAuto === false || prefs.faces || document.hidden || Link.state !== 'ok' || !Video.alive) return;
    try {
      const r = await fetch(BASE + '/api/face?peek=1', { cache: 'no-store' });
      if (!r.ok || F.on) return;
      const st = (await r.json()).st;
      if (!F.on && prefs.faceAuto !== false && (st === 'load' || st === 'learn' || st === 'run')) { F.follow = true; F.show(true); }
    } catch (e) { /* المحاولة التالية بعد ثانيتين */ }
  }, 2000);

  /* ── الجلب ── */
  function want() { return F.on && F.ok && Link.state === 'ok' && !document.hidden && prefs.video && Video.alive; }
  function schedule(ms) { clearTimeout(F.t); F.t = want() ? setTimeout(poll, ms) : 0; }
  async function poll() {
    F.t = 0;
    if (!want() || F.busy) return;
    F.busy = true;
    const ctl = new AbortController(), kill = setTimeout(function () { ctl.abort(); }, 2500);
    let ok = false;
    try {
      const r = await fetch(BASE + '/api/face' + (F.follow ? '?peek=1' : ''), { cache: 'no-store', signal: ctl.signal });
      if (r.status === 404) { F.ok = false; btn.hidden = true; F.show(false); }   // لوحة أُبدلت ببرنامج بلا ذكاء
      else if (r.ok) { take(await r.json()); ok = true; }
    } catch (e) { /* انقطاع أو مهلة: نعيد المحاولة */ }
    clearTimeout(kill);
    F.busy = false;
    F.fails = ok ? 0 : F.fails + 1;
    if (ok && F.follow && F.st === 'off') F.show(false);          // أُخفيت الوجوه على الجوال
    texts();
    schedule(!ok ? 1500 : F.st === 'run' ? 220 : 500);
  }
  F.kick = function () { if (!F.busy) schedule(0); else if (!want()) { clearTimeout(F.t); F.t = 0; } };

  function take(j) {
    if (!j || j.v !== 1) return;
    F.st = j.st || 'off';
    if (Array.isArray(j.kids)) {
      const key = JSON.stringify(j.kids);
      if (key !== F.kidsKey) { F.kidsKey = key; F.kids = j.kids; Family.renderCard(); }
      const miss = j.kids.filter(function (k) { return !kidOf(k[0]) && !(F.asked[k[0]] >= 3); });   // طفل لا نعرف اسمه: أُضيف من الجوال بعد فتح الصفحة
      if (miss.length && Family.refresh()) miss.forEach(function (k) { F.asked[k[0]] = (F.asked[k[0]] | 0) + 1; });
    }
    if (F.st !== 'run') { if (F.faces.length || F.view.length) { F.faces = []; F.view = []; F.dirty = true; } return; }
    if (j.seq !== F.seq) {
      F.seq = j.seq; F.w = j.w | 0; F.h = j.h | 0;
      F.faces = Array.isArray(j.faces) ? j.faces : [];
      F.at = now() - (j.age | 0);
      F.view = merge(F.view, F.faces, now(), F.at, dirAt(F.at));
      F.dirty = true;
      greet();
    }
  }

  /* الوجه قد يغيب عن إطار أو يُقرأ «?» في التفاتة: لا نمحو اسمه ، بل نُبقيه HOLD بعد آخر تعرّف (في مكانه ، أو على الوجه نفسه إن ظهر بلا اسم) */
  const named = function (id) { return !!id && id !== '?'; };
  /* الكاميرا تدور مع السيارة ومع الرأس: الاسم الباقي ينزلق مع مكان صاحبه ، ويخرج من الصورة معه بدل أن يبقى فوق غيره */
  const dirNow = function () { return T.y / 10 + 90 - T.p; };     // + يمين
  function dirAt(t) { let d = dirNow(); for (let i = F.dirs.length - 1; i >= 0; i--) { d = F.dirs[i][1]; if (F.dirs[i][0] <= t) break; } return d; }
  function moved(e, dir) {
    const s = -((((dir - e.dir) % 360) + 540) % 360 - 180) * F.w / VIEW_DEG;
    return [e.f[0] + s, e.f[1], e.f[2] + s, e.f[3]];
  }
  function outside(e, dir) { const b = moved(e, dir), x = (b[0] + b[2]) / 2; return e.seen !== F.at && (x < 0 || x > F.w); }
  function near(a, b) {                                         // المكان نفسه تقريبًا والحجم نفسه تقريبًا
    const wa = a[2] - a[0], wb = b[2] - b[0], m = Math.max(wa, wb);
    return Math.min(wa, wb) > m * 0.5 && Math.hypot((a[0] + a[2] - b[0] - b[2]) / 2, (a[1] + a[3] - b[1] - b[3]) / 2) < m * 0.8;
  }
  function merge(old, faces, t, seen, dir) {
    const used = [], out = [];
    const find = function (test) { for (let i = 0; i < old.length; i++) if (!used[i] && test(old[i])) { used[i] = true; return old[i]; } return null; };
    const byId = faces.map(function (f) { return named(f[5]) ? find(function (o) { return o.id === f[5]; }) : null; });
    faces.forEach(function (f, n) {
      if (named(f[5])) { if (!byId[n]) find(function (o) { return near(moved(o, dir), f); }); out.push({ f: f, id: f[5], at: t, seen: seen, dir: dir }); return; }
      const o = find(function (e) { return near(moved(e, dir), f); });
      const keep = o && named(o.id) && t - o.at < HOLD;
      out.push({ f: f, id: keep ? o.id : f[5], at: keep ? o.at : 0, seen: seen, dir: dir });
    });
    old.forEach(function (o, i) {
      if (!used[i] && named(o.id) && t - o.at < HOLD + FADE && !out.some(function (e) { return e.id === o.id; })) out.push(o);
    });
    return out;
  }

  function kidOf(id) {
    for (let i = 0; i < Family.kids.length; i++) if (Family.kids[i].id === id) return { k: Family.kids[i], i: i };
    return null;
  }
  // تحية لطفل ظهر (أول مرة ، أو بعد غياب دقيقة)
  function greet() {
    const t = now();
    F.faces.forEach(function (f) {
      const id = f[5];
      if (!id || id === '?') return;
      const m = kidOf(id);
      if (!m) return;
      if (!F.seen[id] || t - F.seen[id] > 60000) { toast(tr('face.hi', Family.name(m.k)), 'ok'); buzz(20); }
      F.seen[id] = t;
    });
  }

  /* ── الرسم فوق الفيديو (object-fit: contain) ── */
  function fit() {
    const r = cv.getBoundingClientRect(), d = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(1, Math.round(r.width)), h = Math.max(1, Math.round(r.height));
    if (cv._w !== w || cv._h !== h || cv._d !== d) { cv.width = Math.round(w * d); cv.height = Math.round(h * d); cv._w = w; cv._h = h; cv._d = d; }
  }
  function round(g, x, y, w, h, r) {
    r = Math.min(r, w / 2, h / 2);
    g.beginPath(); g.moveTo(x + r, y); g.arcTo(x + w, y, x + w, y + h, r); g.arcTo(x + w, y + h, x, y + h, r);
    g.arcTo(x, y + h, x, y, r); g.arcTo(x, y, x + w, y, r); g.closePath();
  }
  const fade = function (age, full) { return age < full ? 1 : Math.max(0, 1 - (age - full) / FADE); };
  function draw(t) {
    fit();
    const g = cv.getContext('2d'), d = cv._d, W = cv._w, H = cv._h;
    g.setTransform(d, 0, 0, d, 0, 0);
    g.clearRect(0, 0, W, H);
    F.shown = false;
    if (!F.on || !F.view.length || !F.w || !F.h || !Video.alive) return;
    const nw = img.naturalWidth || F.w, nh = img.naturalHeight || F.h;
    const s = Math.min(W / nw, H / nh), ox = (W - nw * s) / 2, oy = (H - nh * s) / 2;
    const kx = nw * s / F.w, ky = nh * s / F.h;                   // الصناديق بأبعاد الإطار الذي حُلّل
    if (!F.font) F.font = getComputedStyle(document.body).fontFamily;
    const cb = cv.getBoundingClientRect(), covers = [];
    COVERS.forEach(function (q) {
      const e = $(q);
      if (!e || e.hidden || e.closest('[hidden]')) return;
      const r = e.getBoundingClientRect();
      if (r.width && r.height) covers.push([r.left - cb.left - 2, r.top - cb.top - 2, r.right - cb.left + 2, r.bottom - cb.top + 2]);
    });
    const free = function (x0, y0, x1, y1) {
      if (y0 < 2 || y1 > H - 2) return false;
      for (let i = 0; i < covers.length; i++) { const c = covers[i]; if (x0 < c[2] && c[0] < x1 && y0 < c[3] && c[1] < y1) return false; }
      return true;
    };
    const px = clamp(Math.round(Math.min(W, H * 1.6) / 42), 16, 30);   // على شاشة الحاسوب يكبر الاسم مع الفيديو
    g.font = '700 ' + px + 'px ' + F.font; g.textBaseline = 'middle'; g.textAlign = 'center';
    const dir = dirNow();
    F.view.forEach(function (e) {
      const f = e.seen === F.at ? e.f : moved(e, dir), id = e.id, aBox = fade(t - e.seen, STALE), aName = named(id) ? fade(t - e.at, HOLD) : aBox;
      const x = ox + f[0] * kx, y = oy + f[1] * ky, w = (f[2] - f[0]) * kx, h = (f[3] - f[1]) * ky;
      if (w < 4 || h < 4) return;
      const m = named(id) ? kidOf(id) : null;
      const col = m ? Family.ring(m.i) : id === '?' ? '#f2ecfb' : 'rgba(242,236,251,.55)';
      g.globalAlpha = aBox; g.lineWidth = m ? 3 : 2; g.strokeStyle = col;
      g.setLineDash(id ? [] : [5, 4]);
      round(g, x, y, w, h, Math.min(12, w / 5));
      g.shadowColor = 'rgba(0,0,0,.55)'; g.shadowBlur = 4; g.stroke(); g.shadowBlur = 0;
      g.setLineDash([]);
      const label = m ? Family.name(m.k) : id === '?' ? tr('face.unknown') : '';
      if (!label) return;
      g.globalAlpha = aName;
      const tw = Math.ceil(g.measureText(label).width) + px + 6, th = px + 14;
      const lx = clamp(x + w / 2 - tw / 2, 4, Math.max(4, W - tw - 4));
      const spots = [y - th - 4, y + h + 4, y + 4];                 // فوق المربع ، تحته ، داخله من أعلاه
      let ly = spots[0];
      for (let i = 0; i < spots.length; i++) if (free(lx, spots[i], lx + tw, spots[i] + th)) { ly = spots[i]; break; }
      round(g, lx, ly, tw, th, th / 2);
      g.fillStyle = m ? col : 'rgba(21,16,31,.82)'; g.fill();
      g.fillStyle = m ? '#15101f' : '#f2ecfb';
      g.fillText(label, lx + tw / 2, ly + th / 2 + 0.5);
    });
    g.globalAlpha = 1;
    F.shown = true;
  }
  F.frame = function () {
    const w = want();
    if (w !== F.lastWant) { F.lastWant = w; F.dirty = true; texts(); F.kick(); }   // الفيديو أو الاتصال تغيّر
    if (!F.on && !F.shown) return;
    const t = now();
    const n = F.view.length, dir = dirNow(), last = F.dirs[F.dirs.length - 1];
    if (!last || t - last[0] >= 40) { F.dirs.push([t, dir]); while (F.dirs.length && t - F.dirs[0][0] > 1000) F.dirs.shift(); }
    if (Math.abs(dir - F.drawnDir) > 0.5 && F.view.some(function (e) { return e.seen !== F.at; })) F.dirty = true;   // دارت الكاميرا واسمٌ باقٍ على الشاشة
    F.view = F.view.filter(function (e) { return (t - e.seen < STALE + FADE || (named(e.id) && t - e.at < HOLD + FADE)) && !outside(e, dir); });
    const fading = F.view.some(function (e) { return t - e.seen >= STALE || (named(e.id) && t - e.at >= HOLD); });
    if (!F.dirty && F.view.length === n && !(F.shown && fading)) return;   // يرسم عند نتيجة جديدة ، وأثناء التلاشي ، وعند اختفاء وجه
    F.dirty = false; F.drawnDir = dir;
    draw(t);
  };

  /* ── الواجهة ── */
  function texts() {
    btn.classList.toggle('on', F.on);
    btn.setAttribute('aria-pressed', F.on ? 'true' : 'false');
    btn.setAttribute('aria-label', tr(F.on ? 'face.off' : 'face.on')); btn.title = btn.getAttribute('aria-label');
    let k = '';
    if (F.on && F.ok) {
      if (!prefs.video) k = 'face.video';
      else if (Link.state === 'ok' && F.fails < 3) {
        if (F.st === 'load') k = 'face.load';
        else if (F.st === 'learn') k = 'face.learn';
        else if (F.st === 'err') k = 'face.err';
      }
    }
    msg.hidden = !k;
    if (k && msg._k !== k) { msg.textContent = tr(k); msg._k = k; }
  }
  I18n.hooks.push(function () { msg._k = ''; F.font = null; texts(); F.dirty = true; });

  F.show = function (on) {
    on = !!on && F.ok;
    if (F.on === on) { texts(); return; }
    F.on = on;
    if (!on) { clearTimeout(F.t); F.t = 0; F.faces = []; F.view = []; F.seq = -1; F.follow = false; }
    F.dirty = true;
    texts();
    F.kick();
  };
  btn.addEventListener('click', function () {
    prefs.faces = !F.on; prefs.faceAuto = false; F.follow = false; savePrefs();
    F.show(prefs.faces);
    if (F.on && !Family.kids.length && Family.ok) toast(tr('face.nofam'), '');
  });

  // في بطاقة العائلة: أطفال لم يجد الروبوت وجهًا في صورهم
  F.note = function () {
    if (!F.ok) return null;
    const bad = [];
    F.kids.forEach(function (e) { if (e[1] <= 0) { const m = kidOf(e[0]); if (m) bad.push(Family.name(m.k)); } });
    return bad.length ? mk('p', 'hint warn', tr('fam.face.bad', bad.join(tr('list.sep')))) : null;
  };

  F.link = function (s) {
    if (s === 'ok') { check(); F.kick(); }
    else { clearTimeout(F.t); F.t = 0; }
    texts();
  };
  F.reset = function () { F.checked = false; F.seq = -1; F.faces = []; F.view = []; F.kids = []; F.kidsKey = ''; F.dirty = true; };   // أُعيد تشغيل اللوحة
  document.addEventListener('visibilitychange', function () { if (!document.hidden) F.kick(); });
  window.addEventListener('resize', function () { F.dirty = true; });
  btn.hidden = true;
  texts();
  return F;
})();
