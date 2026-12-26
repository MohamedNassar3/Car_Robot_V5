/* ═════════ العائلة: صور الأطفال ، محفوظة في ذاكرة الروبوت نفسه (لا تخرج إلى الإنترنت) ═════════
   على لوحة الكاميرا في /kids: صورة لكل طفل (256×256 jpg) ، وصورة شفافة اختيارية ترقص في الحفلة (png) ،
   والقائمة kids.json = {"v":1,"kids":[{"id":"k…","en":"…","ar":"…","nen":"…","nar":"…","img":"k….jpg"}],"dancer":"dancer-….png",
                         "cheers":[{"f":"cheer-….m4a","kid":"k…","lang":"ar"}]}
   nen/nar = اسم الدلع للتشجيع (اختياري) ، و cheers = تسجيلات تشجيع بأصوات العائلة (kid أو lang فارغ = لأي طفل أو لغة)
   كل هاتف متصل بشبكة الروبوت يراها. لوحة الكاميرا القديمة (بلا تخزين) تخفي الميزة كلها. */
const Family = (function () {
  const F = { kids: [], dancer: '', cheers: [], ok: false, loaded: false, shown: false };
  const RING = ['#6fe3c1', '#ffb86b', '#b8a4ff', '#ff6477', '#28c8ff', '#ffe433'];
  let cardEl = null, editor = null;
  const CAN_CAM = !/NassarCarApp\/1\.[0-4](\D|$)/.test(navigator.userAgent);   // «التقط صورة»: التطبيق 1.4 وما قبله يفتح المعرض بدل الكاميرا

  F.url = function (file) { return BASE + '/kids/' + file; };
  F.name = function (k) { return (I18n.lang === 'ar' ? (k.ar || k.en) : (k.en || k.ar)) || ''; };
  F.nick = function (k) { return (I18n.lang === 'ar' ? (k.nar || k.ar || k.en) : (k.nen || k.en || k.ar)) || ''; };   // للتشجيع
  F.cur = function () { for (let i = 0; i < F.kids.length; i++) if (F.kids[i].id === prefs.kid) return F.kids[i]; return null; };
  F.ring = function (i) { return RING[i % RING.length]; };       // لون الطفل (حلقة صورته ، ومربع وجهه في الفيديو)
  const stamp = function () { return Date.now().toString(36); };

  /* ── التخزين على الروبوت ── */
  async function put(name, bytes) {
    const r = await fetch(BASE + '/api/kids?put=' + name + KQ, { method: 'POST', body: bytes, cache: 'no-store' });
    if (!r.ok) {
      let t = ''; try { t = await r.text(); } catch (e) { /* */ }
      throw new Error(/full/.test(t) ? tr('fam.full') : tr('fam.err'));
    }
  }
  function del(name) { if (name) fetch(BASE + '/api/kids?del=' + name + KQ, { method: 'POST', cache: 'no-store' }).catch(function () { /* */ }); }
  async function saveList() {
    if (!F.loaded) throw new Error(tr('fam.err'));               // القائمة لم تصل بعد: الحفظ الآن يمحو الأطفال المحفوظين
    return put('kids.json', new TextEncoder().encode(JSON.stringify({ v: 1, kids: F.kids, dancer: F.dancer, cheers: F.cheers })));
  }
  function blobOf(cv, type, q) { return new Promise(function (res, rej) { cv.toBlob(function (b) { if (b) res(b); else rej(new Error(tr('fam.err'))); }, type, q); }); }

  /* اللوحة قد تُسقط طلبًا وهي مزدحمة (عدة أجهزة تفتح الصفحة معًا): بلا القائمة تظهر الوجوه بلا أسماء ، فنعيد الطلب حتى يصل */
  let again = 0, wait = 0, asked = 0, busy = false;
  F.load = async function (quiet) {
    if (busy) return;
    busy = true; asked = now(); clearTimeout(again);
    let ok = false, d = null, lost = false;
    try {
      const r = await fetch(BASE + '/api/kids', { cache: 'no-store' });
      ok = r.ok;
      if (ok) {
        const j = await fetch(F.url('kids.json'), { cache: 'no-store' });
        if (j.ok) d = await j.json();
        else if (j.status !== 404) lost = true;                    // 404: لا قائمة بعد
      } else if (r.status !== 404) lost = true;                    // 404: لوحة قديمة بلا تخزين
    } catch (e) { lost = true; }
    busy = false;
    if (lost) {
      wait = Math.min(15000, wait ? wait * 2 : 2000);
      again = setTimeout(function () { if (Link.state === 'ok') F.load(quiet); }, wait);   // وإن انقطع الاتصال يعيدها sync عند عودته
      return;
    }
    wait = 0;
    F.ok = ok;
    F.kids = d && Array.isArray(d.kids) ? d.kids.filter(function (k) { return k && k.id && k.img; }) : [];
    F.dancer = d && typeof d.dancer === 'string' ? d.dancer : '';
    F.cheers = d && Array.isArray(d.cheers) ? d.cheers.filter(function (c) { return c && typeof c.f === 'string' && c.f; }) : [];
    F.loaded = true;
    Party.preload();                                              // تسجيلات التشجيع تُجهَّز مسبقًا فتُسمع بلا تأخير
    F.apply();
    F.renderCard();
    if (!Boot.active && !quiet && !Drive.active) F.welcome();
  };
  F.refresh = function () {                                       // تغيّرت القائمة من جهاز آخر
    if (!F.loaded || !F.ok || busy || now() - asked < 5000) return false;
    F.load(true);
    return true;
  };

  /* ── الصورة على مقبض القيادة ، وفي الشريط العلوي ، وفي الحفلة ── */
  F.apply = function () {
    const k = F.cur(), knob = $('#stick .knob'), who = $('#pWho'), wi = $('#whoImg');
    if (k) { knob.classList.add('face'); knob.style.backgroundImage = 'url("' + F.url(k.img) + '")'; }
    else { knob.classList.remove('face'); knob.style.backgroundImage = ''; }
    who.hidden = !F.kids.length;
    const show = k || F.kids[0];
    if (show) wi.src = F.url(show.img); else wi.removeAttribute('src');
    who.style.opacity = k ? '' : '.55';
    Party.faces();
  };

  /* ── «من سيقود اليوم؟» عند فتح التطبيق ، ومن صورة الشريط العلوي في أي وقت ── */
  F.welcome = function (force) {
    if (VIEWER || !F.kids.length || Boot.active || (F.shown && !force)) return;   // «من سيقود؟» للتطبيق وحده
    F.shown = true;
    const list = $('#whoList');
    list.textContent = '';
    F.kids.forEach(function (k, i) {
      const b = mk('button'); b.type = 'button';
      const im = mk('img'); im.src = F.url(k.img); im.alt = ''; im.style.setProperty('--c', RING[i % RING.length]);
      b.appendChild(im); b.appendChild(mk('span', '', F.name(k)));
      b.addEventListener('click', function () { F.pick(k.id); });
      list.appendChild(b);
    });
    $('#whoSheet').hidden = false;
    Confetti.burst($('#cvWho'), 70);
  };
  F.pick = function (id) {
    prefs.kid = id; savePrefs();
    $('#whoSheet').hidden = true;
    F.apply(); F.renderCard();
    const k = F.cur();
    if (k) { toast(tr('who.hi', F.name(k)), 'ok'); buzz(30); Party.burst(); }
  };
  $('#whoSkip').addEventListener('click', function () { $('#whoSheet').hidden = true; });
  $('#pWho').addEventListener('click', function () { F.welcome(true); });

  /* ── بطاقة العائلة في الضبط ── */
  F.card = function () { cardEl = mk('div', 'card'); editor = null; F.renderCard(); return cardEl; };
  F.renderCard = function () {
    if (!cardEl) return;
    const keep = editor;
    cardEl.textContent = '';
    if (F.loaded && !F.ok) { cardEl.appendChild(mk('p', 'hint', tr('fam.nostore'))); return; }
    cardEl.appendChild(mk('p', 'hint', tr('fam.h')));
    const list = mk('div', 'fam-list'); list.style.marginTop = '10px';
    F.kids.forEach(function (k) {
      const b = mk('button', 'fam-kid'); b.type = 'button';
      b.setAttribute('aria-pressed', k.id === prefs.kid ? 'true' : 'false');
      const im = mk('img'); im.src = F.url(k.img); im.alt = '';
      b.appendChild(im); b.appendChild(mk('span', '', F.name(k)));
      b.addEventListener('click', function () { openEditor(k); });
      list.appendChild(b);
    });
    const add = mk('button', 'fam-kid'); add.type = 'button';
    const plus = mk('span', 'add'); plus.innerHTML = '<svg class="i"><use href="#i-plus"/></svg>';
    add.appendChild(plus); add.appendChild(mk('span', '', tr('fam.add')));
    add.addEventListener('click', function () { openEditor(null); });
    list.appendChild(add);
    cardEl.appendChild(list);
    const note = Faces.note();                                   // صور لم يجد فيها ذكاء الوجوه وجهًا
    if (note) cardEl.appendChild(note);
    if (keep) cardEl.appendChild(keep);
    cardEl.appendChild(dancerRow());
  };

  function field(label, value, dir) {
    const l = mk('label'); l.appendChild(mk('span', '', label));
    const i = document.createElement('input'); i.type = 'text'; i.value = value || ''; i.dir = dir; i.maxLength = 24; i.autocomplete = 'off';
    l.appendChild(i);
    return { node: l, input: i };
  }
  /* زر بتأكيد بلمستين (بلا نوافذ المتصفح) */
  function twoTap(btn, key, keyGo, run) {
    let armed = 0;
    btn.addEventListener('click', function () {
      if (!armed) { btn.className = 'btn warn'; btn.textContent = tr(keyGo); armed = setTimeout(function () { armed = 0; btn.className = 'btn ghost'; btn.textContent = tr(key); }, 4000); return; }
      clearTimeout(armed); armed = 0; run();
    });
  }

  /* محرّر طفل: صورة دائرية تُسحب وتُكبّر لتوسيط الوجه ، واسمه بالإنجليزية والعربية */
  function openEditor(k) {
    const p = mk('div', 'fam-edit'), st = { img: null, ox: 0, oy: 0, z: 1, dirty: !k };
    const crop = mk('div', 'fam-crop'), cv = mk('canvas'); cv.width = cv.height = 256; crop.appendChild(cv);
    const zoom = document.createElement('input'); zoom.type = 'range'; zoom.min = 1; zoom.max = 4; zoom.step = 0.01; zoom.value = 1;
    zoom.setAttribute('aria-label', tr('fam.zoom'));
    const file = document.createElement('input'); file.type = 'file'; file.accept = 'image/*'; file.hidden = true;
    const pick = mk('button', 'btn ghost grow', tr('fam.photo')); pick.type = 'button';
    // capture يفتح كاميرا الهاتف مباشرة ، والخلفية لأن من يصوّر غير الطفل
    const cam = document.createElement('input'); cam.type = 'file'; cam.accept = 'image/*'; cam.setAttribute('capture', 'environment'); cam.hidden = true;
    const shoot = mk('button', 'btn grow', tr('fam.cam')); shoot.type = 'button'; shoot.hidden = !CAN_CAM;
    const pics = mk('div', 'row'); pics.appendChild(shoot); pics.appendChild(pick);
    const en = field(tr('fam.name.en'), k && k.en, 'ltr'), ar = field(tr('fam.name.ar'), k && k.ar, 'rtl');
    const nen = field(tr('fam.nick.en'), k && k.nen, 'ltr'), nar = field(tr('fam.nick.ar'), k && k.nar, 'rtl');
    const save = mk('button', 'btn grow', tr('fam.save')), cancel = mk('button', 'btn ghost grow', tr('fam.cancel'));
    save.type = cancel.type = 'button';
    const row = mk('div', 'row'); row.appendChild(save); row.appendChild(cancel);
    [crop, mk('p', 'hint', tr('fam.crop.h')), zoom, pics, file, cam, en.node, ar.node, nen.node, nar.node, mk('p', 'hint', tr('fam.nick.h')), row]
      .forEach(function (n) { p.appendChild(n); });
    if (k) { const d = mk('button', 'btn ghost', tr('fam.del')); d.type = 'button'; p.appendChild(d); twoTap(d, 'fam.del', 'fam.del.go', function () { remove(k); }); }

    function draw() {
      const g = cv.getContext('2d');
      g.fillStyle = '#15101f'; g.fillRect(0, 0, 256, 256);
      if (!st.img) return;
      const s = Math.max(256 / st.img.naturalWidth, 256 / st.img.naturalHeight) * st.z;
      const w = st.img.naturalWidth * s, h = st.img.naturalHeight * s;
      st.ox = clamp(st.ox, (256 - w) / 2, (w - 256) / 2); st.oy = clamp(st.oy, (256 - h) / 2, (h - 256) / 2);
      g.drawImage(st.img, (256 - w) / 2 + st.ox, (256 - h) / 2 + st.oy, w, h);
    }
    function load(src, fresh) {
      const im = new Image();
      im.onload = function () { st.img = im; st.z = 1; st.ox = st.oy = 0; zoom.value = 1; if (fresh) st.dirty = true; draw(); };
      im.src = src;
    }
    if (k) load(F.url(k.img), false);
    function took(inp) { const f = inp.files && inp.files[0]; if (f) load(URL.createObjectURL(f), true); }
    pick.addEventListener('click', function () { file.click(); });
    shoot.addEventListener('click', function () { cam.click(); });
    file.addEventListener('change', function () { took(file); });
    cam.addEventListener('change', function () { took(cam); });
    zoom.addEventListener('input', function () { st.z = +zoom.value; st.dirty = true; draw(); });
    let pid = null, lx = 0, ly = 0;
    cv.addEventListener('pointerdown', function (e) { if (!st.img) return; pid = e.pointerId; lx = e.clientX; ly = e.clientY; try { cv.setPointerCapture(pid); } catch (x) { /* */ } e.preventDefault(); });
    cv.addEventListener('pointermove', function (e) {
      if (e.pointerId !== pid) return;
      const k2 = 256 / cv.getBoundingClientRect().width;
      st.ox += (e.clientX - lx) * k2; st.oy += (e.clientY - ly) * k2; lx = e.clientX; ly = e.clientY; st.dirty = true; draw();
    });
    cv.addEventListener('pointerup', function () { pid = null; });
    cv.addEventListener('pointercancel', function () { pid = null; });
    cancel.addEventListener('click', function () { editor = null; F.renderCard(); });
    save.addEventListener('click', async function () {
      const ne = en.input.value.trim(), na = ar.input.value.trim();
      if (!st.img || !(ne || na)) { toast(tr('fam.need'), 'err'); return; }
      save.disabled = true;
      try {
        const id = k ? k.id : 'k' + stamp();
        let img = k ? k.img : '';
        if (st.dirty) {
          const name = id + '-' + stamp().slice(-5) + '.jpg';
          await put(name, await (await blobOf(cv, 'image/jpeg', 0.86)).arrayBuffer());
          if (img && img !== name) del(img);
          img = name;
        }
        const kn = nen.input.value.trim(), ka = nar.input.value.trim();
        if (k) { k.en = ne; k.ar = na; k.nen = kn; k.nar = ka; k.img = img; } else F.kids.push({ id: id, en: ne, ar: na, nen: kn, nar: ka, img: img });
        await saveList();
        if (!F.cur()) { prefs.kid = id; savePrefs(); }
        toast(tr('fam.saved'), 'ok');
        editor = null; F.apply(); F.renderCard();
      } catch (e) { toast(e.message || tr('fam.err'), 'err'); }
      save.disabled = false;
    });
    editor = p;
    F.renderCard();
    p.scrollIntoView({ block: 'nearest', behavior: 'smooth' });
  }

  async function remove(k) {
    F.kids = F.kids.filter(function (x) { return x !== k; });
    try { await saveList(); del(k.img); } catch (e) { toast(e.message || tr('fam.err'), 'err'); }
    if (prefs.kid === k.id) { prefs.kid = ''; savePrefs(); }
    editor = null; F.apply(); F.renderCard();
  }

  /* صورة الحفلة: صورة شفافة الخلفية (مثل الملصق) ترقص فوق الفيديو أثناء الرقص */
  function dancerRow() {
    const s = mk('div', 'set');
    s.style.borderBottom = '0'; s.style.marginTop = '8px';
    s.appendChild(mk('b', '', tr('fam.dancer')));
    s.appendChild(mk('p', 'hint', tr('fam.dancer.h')));
    const r = mk('div', 'fam-dancer');
    if (F.dancer) { const im = mk('img'); im.src = F.url(F.dancer); im.alt = ''; r.appendChild(im); }
    const file = document.createElement('input'); file.type = 'file'; file.accept = 'image/png,image/webp,image/*'; file.hidden = true;
    const pick = mk('button', 'btn ghost', tr('fam.dancer.pick')); pick.type = 'button';
    pick.addEventListener('click', function () { file.click(); });
    file.addEventListener('change', function () {
      const f = file.files && file.files[0]; if (!f) return;
      const im = new Image();
      im.onload = async function () {
        const k = Math.min(1, 320 / im.naturalHeight, 480 / im.naturalWidth);
        const cv = mk('canvas'); cv.width = Math.round(im.naturalWidth * k); cv.height = Math.round(im.naturalHeight * k);
        cv.getContext('2d').drawImage(im, 0, 0, cv.width, cv.height);
        pick.disabled = true;
        try {
          const name = 'dancer-' + stamp() + '.png';
          await put(name, await (await blobOf(cv, 'image/png')).arrayBuffer());
          const old = F.dancer; F.dancer = name;
          await saveList(); del(old);
          toast(tr('fam.saved'), 'ok');
        } catch (e) { toast(e.message || tr('fam.err'), 'err'); }
        pick.disabled = false;
        F.apply(); F.renderCard();
      };
      im.src = URL.createObjectURL(f);
    });
    r.appendChild(pick); r.appendChild(file);
    if (F.dancer) {
      const d = mk('button', 'btn ghost', tr('fam.dancer.del')); d.type = 'button';
      d.addEventListener('click', async function () {
        const old = F.dancer; F.dancer = '';
        try { await saveList(); del(old); } catch (e) { toast(e.message || tr('fam.err'), 'err'); }
        F.apply(); F.renderCard();
      });
      r.appendChild(d);
    }
    s.appendChild(r);
    return s;
  }

  I18n.hooks.push(function () { if (F.loaded) F.apply(); });
  return F;
})();
