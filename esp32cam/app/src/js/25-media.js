/* ═════════ الصور والفيديو من بث الكاميرا ═════════
   تُؤخذ من الإطارات نفسها الظاهرة على الشاشة: لا بث ثانٍ ، فلا حمل زائد على لوحة الكاميرا ولا تأخير في القيادة.
   البث على المنفذ 81 يرسل Access-Control-Allow-Origin: * ، و#cam يُطلب بـ crossOrigin=anonymous ، فيُسمح بالرسم منه.
   • داخل تطبيق أندرويد: الجسر window.NassarApp يحفظ في معرض الهاتف (ألبوم NASSAR_CAR) ، والفيديو يُكتب إلى الملف كل ثانية.
   • في متصفح عادي: يُنزَّل الملف (والفيديو يبقى في الذاكرة حتى نهايته ، لذا مدته أقصر). */
const Media = (function () {
  const img = $('#cam'), bShot = $('#btnShot'), bRec = $('#btnRec'), pill = $('#pRec'), tRec = $('#tRec'), flash = $('#shotFlash');
  const APP = window.NassarApp || null;
  const OLD_APP = !APP && /NassarCarApp\//.test(navigator.userAgent);   // تطبيق 1.1 وما قبله: لا جسر ولا تنزيلات
  const MAX_MS = APP ? 30 * 60000 : 5 * 60000;
  const FPS = 25, KBPS = 2500;
  const M = { r: null };                                    // r = التسجيل الجاري (كائن مستقل لكل تسجيل)

  function stamp() {
    const d = new Date(), p = function (n) { return (n < 10 ? '0' : '') + n; };
    return 'NASSAR_CAR_' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '_' + p(d.getHours()) + p(d.getMinutes()) + p(d.getSeconds());
  }
  function ready() { return prefs.video && Video.alive && img.naturalWidth > 0; }
  function b64(blob) {                                      // Blob ← نص base64 بلا البادئة data:…,
    return new Promise(function (res, rej) {
      const fr = new FileReader();
      fr.onload = function () { const s = String(fr.result); res(s.slice(s.indexOf(',') + 1)); };
      fr.onerror = function () { rej(fr.error); };
      fr.readAsDataURL(blob);
    });
  }
  function download(blob, name) {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob); a.download = name;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(function () { URL.revokeObjectURL(a.href); }, 60000);
  }
  function said(r, okKey) {                                 // رد التطبيق: ok | perm | full | err
    if (r === 'ok') { toast(tr(okKey), 'ok'); return true; }
    toast(tr(r === 'perm' ? 'media.perm' : r === 'full' ? 'media.full' : 'media.err'), 'err');
    return false;
  }
  function mmss(ms) { const s = Math.floor(ms / 1000); return (s >= 600 ? '' : '0') + Math.floor(s / 60) + ':' + (s % 60 < 10 ? '0' : '') + (s % 60); }

  /* ── صورة ── */
  M.shot = async function () {
    if (OLD_APP) { toast(tr('media.oldapp'), 'err'); return; }
    if (!ready()) { toast(tr('media.novideo'), 'err'); return; }
    const cv = document.createElement('canvas');
    cv.width = img.naturalWidth; cv.height = img.naturalHeight;
    let blob = null;
    try {
      cv.getContext('2d').drawImage(img, 0, 0);
      blob = await new Promise(function (res, rej) { cv.toBlob(function (b) { if (b) res(b); else rej(new Error('blob')); }, 'image/jpeg', 0.92); });
    } catch (e) { toast(tr('media.err'), 'err'); return; }
    flash.classList.remove('go'); void flash.offsetWidth; flash.classList.add('go');
    buzz(25);
    const name = stamp() + '.jpg';
    if (!APP) { download(blob, name); toast(tr('media.dl'), 'ok'); return; }
    try { said(String(APP.savePhoto(name, await b64(blob))), 'media.saved'); } catch (e) { toast(tr('media.err'), 'err'); }
  };

  /* ── فيديو ── */
  function pickType() {
    if (!window.MediaRecorder || !MediaRecorder.isTypeSupported) return null;
    const list = [['video/mp4;codecs=avc1.42E01F', 'mp4'], ['video/mp4', 'mp4'],
                  ['video/webm;codecs=vp9', 'webm'], ['video/webm;codecs=vp8', 'webm'], ['video/webm', 'webm']];
    for (let i = 0; i < list.length; i++) if (MediaRecorder.isTypeSupported(list[i][0])) return list[i];
    return null;
  }
  function ui() {
    const on = !!M.r;
    bRec.classList.toggle('rec', on);
    bRec.setAttribute('aria-pressed', on ? 'true' : 'false');
    bRec.setAttribute('aria-label', tr(on ? 'media.recstop' : 'media.rec'));
    pill.hidden = !on;
    if (on) tRec.textContent = mmss(now() - M.r.t0);
  }
  I18n.hooks.push(ui);

  M.start = function () {
    if (M.r) return;
    if (OLD_APP) { toast(tr('media.oldapp'), 'err'); return; }
    if (!ready()) { toast(tr('media.novideo'), 'err'); return; }
    const type = pickType(), cv = document.createElement('canvas');
    if (!type || !cv.captureStream) { toast(tr('media.norec'), 'err'); return; }
    cv.width = img.naturalWidth & ~1; cv.height = img.naturalHeight & ~1;   // H.264 يحتاج أبعادًا زوجية
    const cx = cv.getContext('2d');
    let rec;
    try {
      cx.drawImage(img, 0, 0, cv.width, cv.height);
      rec = new MediaRecorder(cv.captureStream(FPS), { mimeType: type[0], videoBitsPerSecond: KBPS * 1000 });
    } catch (e) { toast(tr('media.norec'), 'err'); return; }
    const mime = type[0].split(';')[0], name = stamp() + '.' + type[1];
    const R = { rec: rec, name: name, mime: mime, id: '', parts: [], bad: false, q: Promise.resolve(), t0: now(), lost: 0, why: '' };
    if (APP) {
      let id = '';
      try { id = String(APP.recStart(name, mime)); } catch (e) { id = 'err'; }
      if (!/^r[0-9]+$/.test(id)) { said(id === 'ok' ? 'err' : id, 'media.err'); return; }
      R.id = id;
    }
    rec.ondataavailable = function (ev) {
      if (!ev.data || !ev.data.size) return;
      if (!APP) { R.parts.push(ev.data); return; }
      const part = ev.data;
      R.q = R.q.then(function () { return R.bad ? '' : b64(part); }).then(function (s) {
        if (s && String(APP.recChunk(R.id, s)) !== 'ok') R.bad = true;
      }).catch(function () { R.bad = true; });
    };
    rec.onstop = function () {
      rec.stream.getTracks().forEach(function (t) { t.stop(); });
      if (!APP) {
        if (R.parts.length) { download(new Blob(R.parts, { type: mime }), name); toast(tr(R.why || 'media.dl'), 'ok'); }
        else toast(tr('media.err'), 'err');
        return;
      }
      R.q.then(function () {
        let r = 'err';
        try { r = String(APP.recEnd(R.id, R.bad ? 0 : 1)); } catch (e) { /* */ }
        if (R.bad) toast(tr('media.err'), 'err');
        else said(r, R.why || 'media.vsaved');
      });
    };
    R.draw = setInterval(function () {                       // الإطار الحالي ← لوحة الرسم ← المسجّل
      if (img.naturalWidth > 0) { try { cx.drawImage(img, 0, 0, cv.width, cv.height); } catch (e) { /* */ } }
    }, Math.round(1000 / FPS));
    R.tick = setInterval(function () {
      const t = now() - R.t0;
      R.lost = Video.alive ? 0 : R.lost + 1;
      if (t >= MAX_MS) { R.why = 'media.max'; M.stop(); return; }
      if (!prefs.video || R.lost >= 12 || R.bad) { M.stop(); return; }   // انطفأ الفيديو أو انقطع 3 ثوانٍ أو فشلت الكتابة
      ui();
    }, 250);
    try { rec.start(1000); } catch (e) {
      clearInterval(R.draw); clearInterval(R.tick);
      if (APP) { try { APP.recEnd(R.id, 0); } catch (e2) { /* */ } }
      toast(tr('media.norec'), 'err'); return;
    }
    M.r = R;
    buzz(25);
    ui();
  };
  M.stop = function () {
    const R = M.r;
    if (!R) return;
    M.r = null;
    clearInterval(R.draw); clearInterval(R.tick);
    try { if (R.rec.state !== 'inactive') R.rec.stop(); } catch (e) { /* */ }
    buzz(15);
    ui();
  };
  M.toggle = function () { if (M.r) M.stop(); else M.start(); };
  M.recording = function () { return !!M.r; };

  bShot.addEventListener('click', M.shot);
  bRec.addEventListener('click', M.toggle);
  document.addEventListener('visibilitychange', function () { if (document.hidden) M.stop(); });   // الصفحة تُخفى: احفظ ما سُجّل
  ui();
  return M;
})();
