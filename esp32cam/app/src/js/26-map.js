/* ═════════ خريطة الغرفة في وضع «تجنّب العوائق» ═════════
   لوحة الكاميرا ترسمها وحدها من إطارات الحالة نفسها (السونار والجيرو وخرج المحركات: map_core.h) ، فلا عمل على الأردوينو.
   هنا نجلبها من GET /api/map?r=<آخر rev>&top=<سم/ث> ونرسمها فوق الفيديو: الأعلى = اتجاه الروبوت لحظة بدء الخريطة.
   الرد ثنائي: ترويسة 28 بايتًا (الموضع والاتجاه والحدود) ثم نقاط المسار ثم المربعات (بِتّان لكل مربع 5 سم).
   تظهر وحدها عند دخول وضع التجنّب ، وزر في أدوات الفيديو يظهرها ويخفيها ، ولمسها يكبّرها. */
const RoomMap = (function () {
  const box = $('#mapBox'), cv = $('#cvMap'), btn = $('#btnMap'), msg = $('#mapMsg'), st = $('#mapState'),
        bNew = $('#mapNew'), bSize = $('#mapSize'), bTap = $('#mapTap');
  const M = { on: false, big: false, rev: -1, fl: 0, cell: 5, side: 0, x: 0, y: 0, hd: 0, i0: 0, j0: 0, w: 0, h: 0,
              img: null, path: null, np: 0, gone: false, busy: false, t: 0, dirty: true, view: null, lastM: -1,
              clearReq: false, askedTop: false, arm: 0 };
  const F_ACTIVE = 1, F_LIFTED = 2, F_HAS = 4;
  const COL = [null, [242, 236, 251, 46], [255, 184, 107, 210], [255, 100, 119, 255]];   // مجهول ، فارغ ، عائق محتمل ، عائق

  /* ── البيانات ── */
  function paintCells(bytes, w, h) {                          // مربع = بكسل واحد ؛ الرسم يكبّره بلا تنعيم
    if (!w || !h) { M.img = null; return; }
    const oc = document.createElement('canvas');
    oc.width = w; oc.height = h;
    const g = oc.getContext('2d'), id = g.createImageData(w, h), d = id.data;
    for (let j = 0, c = 0; j < h; j++) {
      const row = (h - 1 - j) * w;                           // الصف الأول (j0) في الأسفل: y يزيد نحو الأعلى
      for (let i = 0; i < w; i++, c++) {
        const v = (bytes[c >> 2] >> ((c & 3) * 2)) & 3;
        if (!v) continue;
        const k = (row + i) * 4, col = COL[v];
        d[k] = col[0]; d[k + 1] = col[1]; d[k + 2] = col[2]; d[k + 3] = col[3];
      }
    }
    g.putImageData(id, 0, 0);
    M.img = oc;
  }
  function take(buf) {
    const v = new DataView(buf);
    if (buf.byteLength < 28 || v.getUint8(0) !== 78 || v.getUint8(1) !== 77 || v.getUint8(2) !== 1) return false;   // 'N' 'M' ، النسخة 1
    const rev = v.getUint32(4, true);
    if (rev !== M.rev) {
      const w = v.getUint16(22, true), h = v.getUint16(24, true), np = v.getUint16(26, true), cells = Math.ceil(w * h / 4);
      if (buf.byteLength < 28 + np * 4 + cells) return false;
      const p = new Int16Array(np * 2);
      for (let q = 0, k = 28; q < np; q++, k += 4) { p[2 * q] = v.getInt16(k, true); p[2 * q + 1] = v.getInt16(k + 2, true); }
      M.path = p; M.np = np;
      M.i0 = v.getUint16(18, true); M.j0 = v.getUint16(20, true); M.w = w; M.h = h;
      paintCells(new Uint8Array(buf, 28 + np * 4, cells), w, h);
      if (M.rev >= 0 && !(v.getUint8(3) & F_HAS)) M.view = null;   // خريطة جديدة: المشهد يبدأ من جديد بلا انزلاق
      M.rev = rev;
    }
    M.fl = v.getUint8(3); M.cell = v.getUint8(8) || 5; M.side = v.getUint16(10, true);
    M.x = v.getInt16(12, true); M.y = v.getInt16(14, true); M.hd = v.getUint16(16, true) / 10;
    M.dirty = true;
    return true;
  }

  /* ── الجلب: كل 0.4 ث في وضع التجنّب ، وكل ثانية غيره ، وفقط والخريطة ظاهرة ── */
  function want() { return M.on && !VIEWER && !M.gone && Link.state === 'ok' && !document.hidden; }   // الخريطة في التطبيق وحده
  function schedule(ms) { clearTimeout(M.t); M.t = want() ? setTimeout(poll, ms) : 0; }
  async function poll() {
    M.t = 0;
    if (!want() || M.busy) return;
    M.busy = true;
    if (Settings.vals[16] === undefined && !M.askedTop) { M.askedTop = true; Settings.read(16); }   // السرعة القصوى المضبوطة ← حساب المسافة
    const top = Settings.vals[16] | 0, clr = M.clearReq;
    M.clearReq = false;
    const ctl = new AbortController(), kill = setTimeout(function () { ctl.abort(); }, 2500);
    let ok = false;
    try {
      const r = await fetch(BASE + '/api/map?r=' + M.rev + (top >= 20 && top <= 250 ? '&top=' + top : '') + (clr ? '&clear=1' : '') + KQ,
                            { cache: 'no-store', signal: ctl.signal });
      if (r.status === 404 || r.status === 500) M.gone = true;   // لوحة بلا خريطة (برنامج أقدم ، أو لا ذاكرة لها)
      else if (r.ok) ok = take(await r.arrayBuffer());
    } catch (e) { /* انقطاع: نعيد المحاولة */ }
    clearTimeout(kill);
    M.busy = false;
    if (!ok && clr) M.clearReq = true;
    texts();
    schedule(M.clearReq ? 0 : !ok ? 1500 : T.m === 3 ? 400 : 1000);
  }
  M.kick = function () { if (!M.busy) schedule(0); };

  /* ── الرسم ── */
  function fit() {
    const r = cv.getBoundingClientRect(), d = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(1, Math.round(r.width)), h = Math.max(1, Math.round(r.height));
    if (cv._w !== w || cv._h !== h || cv._d !== d) { cv.width = Math.round(w * d); cv.height = Math.round(h * d); cv._w = w; cv._h = h; cv._d = d; }
  }
  function target(W, H) {                                      // الإطار الذي يضم الخريطة والمسار والروبوت (سم)
    const c = M.cell, half = M.side / 2;
    let x0 = M.x - 30, x1 = M.x + 30, y0 = M.y - 30, y1 = M.y + 30;
    if (M.img) {
      const ax = (M.i0 - half) * c, ay = (M.j0 - half) * c;
      x0 = Math.min(x0, ax); x1 = Math.max(x1, ax + M.w * c); y0 = Math.min(y0, ay); y1 = Math.max(y1, ay + M.h * c);
    }
    const p = M.path;
    for (let q = 0; q < M.np; q++) {
      const px = p[2 * q], py = p[2 * q + 1];
      if (px < x0) x0 = px; if (px > x1) x1 = px; if (py < y0) y0 = py; if (py > y1) y1 = py;
    }
    const pad = 15, minSpan = 160;
    let sx = x1 - x0 + 2 * pad, sy = y1 - y0 + 2 * pad;
    if (sx < minSpan) sx = minSpan;
    if (sy < minSpan) sy = minSpan;
    return { cx: (x0 + x1) / 2, cy: (y0 + y1) / 2, sc: Math.min(W / sx, H / sy) };
  }
  function draw() {
    fit();
    const g = cv.getContext('2d'), d = cv._d, W = cv._w, H = cv._h;
    g.setTransform(d, 0, 0, d, 0, 0);
    g.clearRect(0, 0, W, H);
    const tv = target(W, H);
    if (!M.view) M.view = tv;
    else {                                                      // المشهد ينزلق برفق نحو الإطار الجديد بدل القفز
      const V0 = M.view, k = 0.22;
      V0.cx += (tv.cx - V0.cx) * k; V0.cy += (tv.cy - V0.cy) * k; V0.sc += (tv.sc - V0.sc) * k;
      if (Math.abs(tv.cx - V0.cx) * V0.sc > 0.5 || Math.abs(tv.cy - V0.cy) * V0.sc > 0.5 || Math.abs(tv.sc / V0.sc - 1) > 0.004) M.dirty = true;
      else M.view = tv;
    }
    const V = M.view, sc = V.sc;
    const X = function (x) { return W / 2 + (x - V.cx) * sc; }, Y = function (y) { return H / 2 - (y - V.cy) * sc; };

    // شبكة كل متر
    g.lineWidth = 1; g.strokeStyle = 'rgba(184,164,255,.10)';
    g.beginPath();
    for (let x = Math.ceil((V.cx - W / 2 / sc) / 100) * 100; X(x) < W; x += 100) { const a = Math.round(X(x)) + 0.5; g.moveTo(a, 0); g.lineTo(a, H); }
    for (let y = Math.ceil((V.cy - H / 2 / sc) / 100) * 100; Y(y) > 0; y += 100) { const b = Math.round(Y(y)) + 0.5; g.moveTo(0, b); g.lineTo(W, b); }
    g.stroke();

    // المربعات
    if (M.img) {
      const c = M.cell, half = M.side / 2, ax = (M.i0 - half) * c, ay = (M.j0 - half) * c;
      g.imageSmoothingEnabled = false;
      g.drawImage(M.img, X(ax), Y(ay + M.h * c), M.w * c * sc, M.h * c * sc);
    }

    // نقطة البداية والمسار
    if (M.fl & F_HAS || M.np) {
      g.beginPath(); g.arc(X(0), Y(0), M.big ? 4 : 3, 0, 7); g.strokeStyle = 'rgba(111,227,193,.9)'; g.lineWidth = 1.5; g.stroke();
    }
    if (M.np > 1) {
      const p = M.path;
      g.beginPath(); g.moveTo(X(p[0]), Y(p[1]));
      for (let q = 1; q < M.np; q++) g.lineTo(X(p[2 * q]), Y(p[2 * q + 1]));
      g.lineTo(X(M.x), Y(M.y));
      g.lineJoin = 'round'; g.lineCap = 'round'; g.lineWidth = M.big ? 2.2 : 1.6; g.strokeStyle = 'rgba(184,164,255,.85)'; g.stroke();
    }

    // الروبوت: مثلث بحجم السيارة تقريبًا (لا يصغر عن 6 بكسل) نحو اتجاهه
    const s = Math.max(M.big ? 8 : 6, 12 * sc);
    g.save();
    g.translate(X(M.x), Y(M.y)); g.rotate(M.hd * Math.PI / 180);
    g.shadowColor = 'rgba(184,164,255,.9)'; g.shadowBlur = M.big ? 10 : 6;
    g.beginPath(); g.moveTo(0, -s); g.lineTo(s * 0.72, s * 0.7); g.lineTo(0, s * 0.38); g.lineTo(-s * 0.72, s * 0.7); g.closePath();
    g.fillStyle = (M.fl & F_LIFTED) ? '#a89cc2' : '#f2ecfb'; g.fill();
    g.restore();

    // مقياس الرسم (في العرض الكبير)
    if (M.big) {
      const m = 100 * sc > W * 0.35 ? 50 : 100, len = m * sc, x0 = 12, y0 = H - 12;
      g.strokeStyle = 'rgba(242,236,251,.8)'; g.lineWidth = 2;
      g.beginPath(); g.moveTo(x0, y0 - 5); g.lineTo(x0, y0); g.lineTo(x0 + len, y0); g.lineTo(x0 + len, y0 - 5); g.stroke();
      if (!M.font) M.font = getComputedStyle(document.body).fontFamily;
      g.font = '700 11px ' + M.font; g.fillStyle = 'rgba(242,236,251,.9)'; g.textAlign = 'center'; g.textBaseline = 'bottom';
      g.fillText(m === 100 ? tr('map.m', 1) : tr('map.cm', 50), x0 + len / 2, y0 - 4);
    }
  }
  M.frame = function () {
    if (!M.on || !M.dirty) return;
    M.dirty = false;
    draw();
  };

  /* ── الواجهة ── */
  function texts() {
    btn.classList.toggle('on', M.on);
    btn.setAttribute('aria-pressed', M.on ? 'true' : 'false');
    btn.setAttribute('aria-label', tr(M.on ? 'map.hide' : 'map.show')); btn.title = btn.getAttribute('aria-label');
    bSize.setAttribute('aria-label', tr('map.small')); bSize.title = bSize.getAttribute('aria-label');
    bTap.setAttribute('aria-label', tr('map.big'));
    const live = !!(M.fl & F_ACTIVE) && T.m === 3;
    st.textContent = tr(live ? 'map.live' : 'map.paused'); st.dataset.on = live ? '1' : '0';
    bNew.textContent = tr(M.arm ? 'map.sure' : 'map.new'); bNew.classList.toggle('arm', !!M.arm);
    let k = '';
    if (M.gone) k = 'map.na';
    else if (M.fl & F_LIFTED) k = 'map.lifted';
    else if (M.rev >= 0 && !(M.fl & F_HAS) && M.np < 2) k = T.m === 3 ? 'map.wait' : 'map.empty';
    else if (M.rev < 0) k = Link.state === 'ok' ? '' : 'map.empty';
    msg.hidden = !k;
    if (k && msg._k !== k) { msg.textContent = tr(k); msg._k = k; }
  }
  I18n.hooks.push(function () { msg._k = ''; M.font = null; texts(); M.dirty = true; });

  M.show = function (on) {
    on = !!on && !VIEWER;                                       // المشاهد (المتصفح) بلا خريطة
    if (M.on === on) return;
    M.on = on;
    box.hidden = !on;
    if (!on) { M.size(false); clearTimeout(M.t); M.t = 0; }
    else { M.view = null; M.dirty = true; M.kick(); }
    texts();
  };
  M.size = function (big) {
    big = !!big;
    if (M.big === big) return;
    M.big = big;
    box.classList.toggle('big', big);
    M.view = null; M.dirty = true;
    disarm();
    texts();
    if (big) bSize.focus({ preventScroll: true });
  };
  function disarm() { clearTimeout(M.arm); M.arm = 0; }
  bNew.addEventListener('click', function () {               // لمستان: الأولى تطلب التأكيد ثلاث ثوانٍ ، والثانية تمسح
    if (!M.arm) { M.arm = setTimeout(function () { M.arm = 0; texts(); }, 3000); texts(); return; }
    disarm();
    M.clearReq = true; M.kick();
    buzz(20);
    texts();
  });
  bSize.addEventListener('click', function () { M.size(false); });
  bTap.addEventListener('click', function () { M.size(true); });
  btn.addEventListener('click', function () { M.show(!M.on); });

  /* من UI.tele عند تغيّر الوضع: دخول وضع التجنّب يُظهر الخريطة */
  M.mode = function (m) {
    if (m === 3 && M.lastM !== 3) M.show(true);
    M.lastM = m;
    texts();
    if (M.on) M.kick();
  };
  M.link = function (s) {                                       // عاد الاتصال: نكمل ؛ انقطع: نتوقف
    if (s === 'ok') M.kick();
    else { clearTimeout(M.t); M.t = 0; M.askedTop = false; }
    texts();
  };
  M.reset = function () { M.rev = -1; M.view = null; };          // أُعيد تشغيل لوحة الكاميرا: خريطتها بدأت من جديد
  document.addEventListener('visibilitychange', function () { if (!document.hidden) M.kick(); });
  window.addEventListener('resize', function () { M.dirty = true; });
  texts();
  return M;
})();
