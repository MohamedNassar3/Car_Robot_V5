/* ═════════ بناء محتوى اللوحات: الأوضاع والإضاءة والاستدارة ═════════ */
function mk(tag, cls, text) { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; }
const DANCES = ['dance.all', 'dance.r1', 'dance.r2', 'dance.r3', 'dance.r4', 'dance.r5'];     // أسماء مقاطع الرقص بترتيبها في الأردوينو

(function buildModes() {
  const list = $('#modeList');
  MODES.forEach(function (o) {
    const b = mk('button', 'mrow'); b.type = 'button'; b.dataset.m = o.m; if (o.sonar) b.dataset.sonar = '1';
    const ic = mk('span', 'ic'); ic.innerHTML = '<svg class="i"><use href="#' + o.ic + '"/></svg>';
    const tx = mk('span'); tx.appendChild(tk('b', '', 'mode.' + o.m + '.n')); tx.appendChild(tk('small', '', 'mode.' + o.m + '.d'));
    b.appendChild(ic); b.appendChild(tx); b.setAttribute('aria-pressed', 'false');
    b.addEventListener('click', function () { Modes.set(o.m, o.m === 5 ? prefs.dance : 0); });
    list.appendChild(b);
  });
  const dc = $('#danceChips');
  DANCES.forEach(function (key, n) {                                   // «الكل» ثم المقاطع الخمسة بأسمائها
    const b = tk('button', '', key);
    b.type = 'button'; b.dataset.n = n; b.setAttribute('aria-pressed', 'false');
    b.addEventListener('click', function () { prefs.dance = n; savePrefs(); Modes.set(5, n); UI.modes(); });
    dc.appendChild(b);
  });
  const mrow = mk('div', 'row'); mrow.style.marginTop = '12px';        // الموسيقى من الهاتف أثناء الرقص: مفتاح تشغيل
  const ml = tk('b', 'grow', 'dance.music'); ml.style.fontSize = '14px';
  const mu = mk('button', 'sw'); mu.type = 'button'; mu.id = 'danceMusic'; mu.setAttribute('role', 'switch');
  mu.dataset.i18nAttr = 'aria-label:dance.music'; trAttrs(mu);
  mu.setAttribute('aria-checked', prefs.music ? 'true' : 'false');
  mu.addEventListener('click', function () { Party.toggleMusic(); UI.modes(); });
  mrow.appendChild(ml); mrow.appendChild(mu);
  dc.parentNode.appendChild(mrow);
  const sw = $('#swatches');
  [['#ffffff', [255, 255, 255]], ['#ff3a4d', [255, 40, 60]], ['#ff9a1f', [255, 150, 30]], ['#ffe433', [255, 230, 50]],
   ['#3dff7a', [60, 255, 120]], ['#28c8ff', [40, 200, 255]], ['#3c5aff', [60, 90, 255]], ['#be46ff', [190, 70, 255]]].forEach(function (c, i) {
    const b = mk('button'); b.type = 'button'; b.style.background = c[0];
    b.dataset.i18nAttr = 'aria-label:led.c' + i + ';title:led.c' + i; trAttrs(b);           // اسم اللون للقارئ الصوتي وللتلميح ؛ الزر دائرة ملوّنة بلا نص
    b.addEventListener('click', function () { Led.set(c[1][0], c[1][1], c[1][2]); });
    sw.appendChild(b);
  });
  function pill(key, fn) {
    const b = tk('button', 'off', key); b.type = 'button'; b.style.width = 'auto'; b.style.padding = '0 12px'; b.style.borderRadius = '19px';
    b.addEventListener('click', fn); sw.appendChild(b);
  }
  pill('led.off', function () { Led.set(0, 0, 0); });
  pill('led.auto', function () { Led.auto(); });
  const tc = $('#turnChips');
  [-180, -90, -45, 45, 90, 180].forEach(function (deg) {
    const b = tk('button', '', deg < 0 ? 'dir.l' : 'dir.r', Math.abs(deg)); b.type = 'button';
    b.addEventListener('click', function () { Turn.by(deg); });
    tc.appendChild(b);
  });
})();

/* ═════════ الضبط ═════════ */
const Settings = (function () {
  const S = { vals: {}, rows: {}, built: false, diag: null, timer: 0, local: null };
  const body = $('#setBody');
  const pct = function (v) { return Math.round(v / 2.55) + '%'; };
  const cm = function (v) { return tr('u.cm', v); };
  const hz = function (v) { return tr('u.hz', v); };
  const ms = function (v) { return tr('u.ms', v); };
  const cms = function (v) { return tr('u.cms', v); };
  /* k: مفتاح العنوان في القاموس ؛ والشرح (إن وُجد) مفتاحه k + '.h'
     need: [رقم معامل ، قيمة] = الصف فعّال فقط حين يساوي ذلك المعامل هذه القيمة (وإلا يظهر باهتًا ومعطّلًا) */
  const PDEF = [
    { sec: 's.drive', rows: [
      { id: 1, k: 'p.1', min: 40, max: 255, step: 5, f: pct },
      { id: 13, k: 'p.13', sw: true }] },
    { sec: 's.accel', rows: [
      { id: 6, k: 'p.6', sw: true },
      { id: 18, k: 'p.18', min: 50, max: 2000, step: 50, f: ms, need: [6, 1] },
      { id: 19, k: 'p.19', min: 30, max: 1500, step: 10, f: ms, need: [6, 1] },
      { id: 20, k: 'p.20', min: 50, max: 1500, step: 10, f: ms, need: [6, 1] }] },
    { sec: 's.guard', rows: [
      { id: 2, k: 'p.2', sw: true },
      { id: 15, k: 'p.15', sw: true },
      { id: 3, k: 'p.3', min: 5, max: 100, step: 1, f: cm },
      { id: 4, k: 'p.4', min: 10, max: 250, step: 1, f: cm, need: [15, 0] },
      { id: 16, k: 'p.16', min: 20, max: 250, step: 1, f: cms, need: [15, 1] },
      { id: 17, k: 'p.17', min: 3, max: 100, step: 1, f: cm, need: [15, 1] }] },
    { sec: 's.auto', rows: [
      { id: 11, k: 'p.11', min: 60, max: 255, step: 5, f: pct },
      { id: 10, k: 'p.10', min: 10, max: 100, step: 1, f: cm },
      { id: 12, k: 'p.12', min: 50, max: 255, step: 5, f: pct },
      { id: 8, k: 'p.8', min: 20, max: 600, step: 10, f: function (v) { return v; } }] },
    { sec: 's.light', rows: [
      { id: 7, k: 'p.7', min: 0, max: 255, step: 5, f: pct },
      { id: 5, k: 'p.5', min: 1, max: 20, step: 1, f: hz }] },
    { sec: 's.adv', rows: [
      { id: 9, k: 'p.9', min: 100, max: 5000, step: 100, f: ms }] }
  ];
  const hintOf = function (k) { return hasTr(k + '.h') ? tr(k + '.h') : ''; };

  function switchRow(title, hint, get, set) {
    const row = mk('div', 'set'), r = mk('div', 'row'), g = mk('div', 'grow');
    g.appendChild(mk('b', '', title)); if (hint) g.appendChild(mk('p', 'hint', hint));
    const sw = mk('button', 'sw'); sw.type = 'button'; sw.setAttribute('role', 'switch'); sw.setAttribute('aria-label', title);
    function show(on) { sw.setAttribute('aria-checked', on ? 'true' : 'false'); }
    sw.addEventListener('click', function () { const on = sw.getAttribute('aria-checked') !== 'true'; show(on); set(on); });
    r.appendChild(g); r.appendChild(sw); row.appendChild(r);
    show(get());
    return { node: row, set: show };
  }
  function sliderRow(d) {
    const title = tr(d.k), hint = hintOf(d.k);
    const row = mk('div', 'set'), top = mk('div', 'top'), lab = mk('b', '', title), val = mk('span', 'num', '--');
    top.appendChild(lab); top.appendChild(val);
    const inp = document.createElement('input'); inp.type = 'range'; inp.min = d.min; inp.max = d.max; inp.step = d.step; inp.value = d.min;
    inp.setAttribute('aria-label', title); inp.disabled = true;
    inp.addEventListener('input', function () { val.textContent = d.f(+inp.value); });
    inp.addEventListener('change', function () { write(d.id, +inp.value); });
    row.appendChild(top); row.appendChild(inp);
    if (hint) row.appendChild(mk('p', 'hint', hint));
    let off = false;
    return {
      node: row,
      set: function (v) { inp.disabled = off; inp.value = v; val.textContent = d.f(v); inp.dataset.read = '1'; },
      dim: function (o) { off = o; row.classList.toggle('dim', o); if (inp.dataset.read) inp.disabled = o; }
    };
  }
  /* الصفوف التابعة لمعامل آخر (need): باهتة ومعطّلة حين لا تنطبق */
  function deps() {
    PDEF.forEach(function (g) {
      g.rows.forEach(function (d) {
        if (!d.need || !S.rows[d.id] || !S.rows[d.id].dim) return;
        const v = S.vals[d.need[0]];
        S.rows[d.id].dim(v !== undefined && v !== null && +v !== d.need[1]);
      });
    });
  }
  function chipsRow(items, get, set) {
    const c = mk('div', 'chips'), bs = [];
    items.forEach(function (it) {
      const b = mk('button', '', it[0]); b.type = 'button';
      b.addEventListener('click', function () { set(it[1]); show(); });
      bs.push([b, it[1]]); c.appendChild(b);
    });
    function show() { bs.forEach(function (x) { x[0].setAttribute('aria-pressed', get() === x[1] ? 'true' : 'false'); }); }
    show();
    return { node: c, show: show };
  }

  async function read(id) {
    try {
      const r = await Cmd.send(16, { D1: id }, { tries: 3 });
      S.vals[id] = r;
      if (S.rows[id]) S.rows[id].set(r);
      if (id === 3) G.stop = r;
      if (id === 4) G.slow = r;
      if (id === 5 && r > 0) prefs.telem = r;
      deps();
      Scope.dirty = true;
      return r;
    } catch (e) { return null; }
  }
  async function write(id, v) {
    try {
      const r = await Cmd.send(16, { D1: id, D2: v }, { tries: 2 });
      S.vals[id] = r; if (S.rows[id]) S.rows[id].set(r);
      deps();
      if (id === 5) { prefs.telem = r; savePrefs(); }
      if (id === 3 || id === 4) { await read(3); await read(4); }       // الجهاز يُبقي الحدّين متباعدين 5 سم على الأقل
    } catch (e) { toast(e.msg, 'err'); await read(id); }
  }
  S.readGuard = async function () { await read(3); await read(4); };
  S.read = read;                                                       // خريطة الغرفة تقرأ السرعة القصوى (المعامل 16)
  async function readAll() {
    const ids = PDEF.reduce(function (a, g) { return a.concat(g.rows.map(function (r) { return r.id; })); }, []);
    for (let i = 0; i < ids.length && Sheets.cur === 'set'; i += 4) await Promise.all(ids.slice(i, i + 4).map(read));
  }

  /* بطاقة إجراء بتأكيد بلمستين (بلا نوافذ المتصفح): اللمسة الأولى تحوّل الزر إلى طلب تأكيد لأربع ثوانٍ ، والثانية تنفّذ.
     proto: أقل نسخة بروتوكول يدعم الأمر ؛ تختفي البطاقة مع برنامج أقدم */
  function actionCard(k, proto, run) {
    const card = mk('div', 'card'); card.dataset.proto = proto;
    card.appendChild(mk('b', '', tr(k + '.t')));
    card.appendChild(mk('p', 'hint', tr(k + '.h')));
    const b = mk('button', 'btn ghost', tr(k + '.b')); b.type = 'button'; b.style.width = '100%'; b.style.marginTop = '10px';
    let armed = 0;
    function idle() { clearTimeout(armed); armed = 0; b.className = 'btn ghost'; b.textContent = tr(k + '.b'); }
    b.addEventListener('click', async function () {
      if (!armed) { b.className = 'btn warn'; b.textContent = tr(k + '.go'); armed = setTimeout(idle, 4000); return; }
      idle(); b.disabled = true;
      try { await run(b); } finally { b.disabled = false; b.textContent = tr(k + '.b'); }
    });
    card.appendChild(b);
    return card;
  }
  function gate() { $$('[data-proto]', body).forEach(function (el) { el.hidden = !(INFO.ok && INFO.proto >= +el.dataset.proto); }); }

  S.build = function () {
    if (S.built) return;
    S.built = true;
    const local = [];
    function sec(title) { body.appendChild(mk('div', 'sec', title)); }

    sec(tr('s.lang'));                                                  // العنوان بلغتين دائمًا ، وكل اسم لغة مكتوب بلغته
    const card0 = mk('div', 'card');
    const codes = Object.keys(LANGS);
    const lc = chipsRow(codes.map(function (c) { return [LANGS[c].name, c]; }), function () { return I18n.lang; }, function (c) { I18n.set(c); });
    $$('button', lc.node).forEach(function (b, i) { b.lang = codes[i]; b.dataset.lang = codes[i]; });
    lc.node.setAttribute('role', 'group'); lc.node.setAttribute('aria-label', tr('lang.aria')); lc.node.id = 'langChips';
    card0.appendChild(lc.node); body.appendChild(card0);

    sec(tr('s.video'));
    const card1 = mk('div', 'card');
    const vsw = switchRow(tr('v.show'), tr('v.show.h'), function () { return prefs.video; }, function (on) { if (on !== prefs.video) Video.toggle(); });
    local.push(function () { vsw.set(prefs.video); });
    card1.appendChild(vsw.node);
    const qrow = mk('div', 'set'); qrow.appendChild(mk('b', '', tr('v.q')));
    const qc = chipsRow([[tr('v.q.0'), 0], [tr('v.q.1'), 1], [tr('v.q.2'), 2], [tr('v.q.3'), 3]], function () { return prefs.vq; }, function (q) { Video.quality(q); });
    qc.node.style.marginTop = '8px'; qrow.appendChild(qc.node);
    qrow.appendChild(mk('p', 'hint', tr('v.q.h')));
    card1.appendChild(qrow); body.appendChild(card1);

    sec(tr('s.phone'));
    const card2 = mk('div', 'card');
    [switchRow(tr('ph.lefty'), tr('ph.lefty.h'), function () { return prefs.lefty; },
        function (on) { prefs.lefty = on; savePrefs(); $('#app').dataset.lefty = on ? '1' : '0'; }),
     switchRow(tr('ph.mirror'), tr('ph.mirror.h'), function () { return prefs.mirror; },
        function (on) { prefs.mirror = on; savePrefs(); HeadPad.layout(); Scope.dirty = true; }),
     switchRow(tr('ph.haptic'), tr('ph.haptic.h'), function () { return prefs.haptic; },
        function (on) { prefs.haptic = on; savePrefs(); })
    ].forEach(function (r) { card2.appendChild(r.node); });
    body.appendChild(card2);

    sec(tr('s.family'));                                                // صور الأطفال (محفوظة في الروبوت)
    body.appendChild(Family.card());

    const extra = {
      /* البرنامج 2.2: قياس السرعة القصوى أمام جدار (الأمر 24) ؛ الرد = السرعة المقيسة وقد حُفظت في المعامل 16 */
      's.guard': actionCard('cal', 4, async function (b) {
        b.textContent = tr('cal.run');
        try {
          const v = await Cmd.send(24, null, { tries: 1, timeout: 9000 });
          S.vals[16] = v; if (S.rows[16]) S.rows[16].set(v); deps();
          toast(tr('toast.cal', v), 'ok');
        } catch (e) { toast(e.msg, 'err'); }
      }),
      /* البرنامج 2.2: الإعدادات محفوظة في الروبوت ؛ إعادتها كلها للافتراضي (N16 D1=0 D2=1) ثم قراءتها من جديد */
      's.adv': actionCard('rst', 4, async function () {
        try {
          await Cmd.send(16, { D1: 0, D2: 1 }, { tries: 1, timeout: 2500 });
          toast(tr('toast.rst'), 'ok');
          await readAll();
          await S.readGuard();
        } catch (e) { toast(e.msg, 'err'); }
      })
    };
    PDEF.forEach(function (g) {
      sec(tr(g.sec));
      const card = mk('div', 'card');
      g.rows.forEach(function (d) {
        const r = d.sw ? switchRow(tr(d.k), hintOf(d.k), function () { return !!S.vals[d.id]; }, function (on) { write(d.id, on ? 1 : 0); }) : sliderRow(d);
        S.rows[d.id] = r; card.appendChild(r.node);
      });
      body.appendChild(card);
      if (extra[g.sec]) body.appendChild(extra[g.sec]);
    });

    sec(tr('s.gyro'));
    const gc = mk('div', 'card');
    const b1 = mk('button', 'btn ghost', tr('g.cal')); b1.type = 'button';
    b1.addEventListener('click', async function () {
      b1.disabled = true; toast(tr('toast.still'));
      try { await Cmd.send(20, { D1: 0 }, { tries: 1, timeout: 9000 }); toast(tr('toast.calibrated'), 'ok'); } catch (e) { toast(e.msg, 'err'); }
      b1.disabled = false;
    });
    const b2 = mk('button', 'btn ghost', tr('g.zero')); b2.type = 'button';
    b2.addEventListener('click', async function () { try { await Cmd.send(20, { D1: 1 }); toast(tr('toast.zeroed'), 'ok'); } catch (e) { toast(e.msg, 'err'); } });
    const rr = mk('div', 'row'); b1.classList.add('grow'); b2.classList.add('grow'); rr.appendChild(b1); rr.appendChild(b2);
    gc.appendChild(rr);
    gc.appendChild(mk('p', 'hint', tr('g.h')));
    body.appendChild(gc);

    sec(tr('s.info'));
    const dc = mk('div', 'card'); S.diag = mk('div', 'diag'); dc.appendChild(S.diag); body.appendChild(dc);
    sec(tr('s.keys'));
    body.appendChild(mk('p', 'hint', tr('keys.h')));
    S.local = local;
  };

  function diag() {
    if (!S.diag) return;
    const h = Link.hdr || {}, tl = T;
    S.diag.textContent =
      'firmware ' + (INFO.ok ? INFO.name + ' ' + INFO.ver + ' (proto ' + INFO.proto + ', gyro ' + INFO.gyro + ', sonar ' + INFO.sonar + ', drops ' + INFO.drops + ')' : 'not detected') + '\n' +
      'bridge ' + (Link.ver || '?') + '  rtt ' + Math.round(Link.rtt) + ' ms  polls ' + Link.n + '  fails ' + Link.fails + '\n' +
      'gaps ' + Link.gaps + '  txfull ' + Link.txfull + '  bad ' + Link.bad + '  resets ' + Link.resets + '  uno-age ' + (h.a === undefined ? '?' : h.a) + ' ms' +
      '  auto-stops ' + (h.x === undefined ? '?' : h.x + (h.r ? ' (last ' + (h.r === 2 ? 'phone left' : 'app silent') + ')' : '')) +
      '  audio ' + Party.state() + '\n' +
      'm=' + tl.m + ' d=' + tl.d + ' v=' + (tl.v / 100).toFixed(2) + ' y=' + (tl.y / 10).toFixed(1) + ' s=' + tl.s + ' p=' + tl.p + ' f=' + tl.f + ' L/R=' + tl.a + '/' + tl.b;
  }
  S.open = function () {
    S.build();
    S.sync();
    gate();
    readAll();
    clearInterval(S.timer);
    S.timer = setInterval(function () { if (Sheets.cur !== 'set') { clearInterval(S.timer); return; } gate(); diag(); }, 500);
    diag();
  };
  S.sync = function () { if (S.local) S.local.forEach(function (f) { f(); }); };

  /* تبديل اللغة: نعيد بناء اللوح بالنصوص الجديدة ونردّ القيم المقروءة من الروبوت إلى مواضعها ونحفظ موضع التمرير والتركيز */
  S.rebuild = function () {
    const top = body.scrollTop, focus = document.activeElement && body.contains(document.activeElement) ? document.activeElement.dataset.lang : '';
    body.textContent = '';
    S.built = false; S.rows = {}; S.local = null; S.diag = null;
    S.build(); S.sync();
    Object.keys(S.vals).forEach(function (id) { if (S.rows[id]) S.rows[id].set(S.vals[id]); });
    deps();
    gate();
    diag();
    body.scrollTop = top;
    if (focus) { const b = $('[data-lang="' + focus + '"]', body); if (b) b.focus(); }
  };
  I18n.hooks.push(function () { if (S.built) S.rebuild(); });
  return S;
})();
