/* ═════════ زينة متطايرة على لوحة رسم (حفلة الرقص ، وشاشة «من سيقود اليوم؟») ═════════ */
const Confetti = (function () {
  const C = { list: [] };                                       // اللوحات النشطة: { cv ، parts ، rain }
  const COLS = ['#6fe3c1', '#ffb86b', '#ff6477', '#b8a4ff', '#28c8ff', '#ffe433', '#ffffff'];
  function piece(w, h, burst) {
    return {
      x: burst ? w / 2 + (Math.random() - 0.5) * w * 0.2 : Math.random() * w,
      y: burst ? h * 0.45 : -12 - Math.random() * h * 0.3,
      vx: burst ? (Math.random() - 0.5) * 0.7 : (Math.random() - 0.5) * 0.04,
      vy: burst ? -0.2 - Math.random() * 0.45 : 0.035 + Math.random() * 0.05,
      r: Math.random() * 6.28, vr: (Math.random() - 0.5) * 0.012, s: 5 + Math.random() * 6,
      c: COLS[Math.floor(Math.random() * COLS.length)], g: burst ? 0.0009 : 0.00002
    };
  }
  function entry(cv, rain) {
    for (let i = 0; i < C.list.length; i++) if (C.list[i].cv === cv) { if (rain) C.list[i].rain = true; return C.list[i]; }
    const e = { cv: cv, parts: [], rain: !!rain };
    C.list.push(e);
    return e;
  }
  C.start = function (cv) { entry(cv, true); };
  C.stop = function (cv) {
    C.list = C.list.filter(function (e) { return e.cv !== cv; });
    const g = cv.getContext('2d'); g.setTransform(1, 0, 0, 1, 0, 0); g.clearRect(0, 0, cv.width, cv.height);
  };
  C.burst = function (cv, n) {
    const e = entry(cv, false), w = cv.clientWidth || 300, h = cv.clientHeight || 300;
    for (let i = 0; i < n; i++) e.parts.push(piece(w, h, true));
  };
  C.frame = function (dt) {
    for (let i = C.list.length - 1; i >= 0; i--) {
      const e = C.list[i], cv = e.cv, w = cv.clientWidth, h = cv.clientHeight;
      if (!w || !h) continue;                                   // اللوحة مخفية الآن
      if (!e.rain && !e.parts.length) { C.stop(cv); continue; }
      const d = Math.min(window.devicePixelRatio || 1, 2);
      if (cv.width !== Math.round(w * d) || cv.height !== Math.round(h * d)) { cv.width = Math.round(w * d); cv.height = Math.round(h * d); }
      const g = cv.getContext('2d');
      g.setTransform(d, 0, 0, d, 0, 0); g.clearRect(0, 0, w, h);
      if (e.rain && e.parts.length < 46 && Math.random() < 0.35) e.parts.push(piece(w, h, false));
      e.parts = e.parts.filter(function (p) {
        p.vy += p.g * dt; p.x += p.vx * dt; p.y += p.vy * dt; p.r += p.vr * dt;
        g.save(); g.translate(p.x, p.y); g.rotate(p.r); g.fillStyle = p.c; g.fillRect(-p.s / 2, -p.s / 4, p.s, p.s / 2); g.restore();
        return p.y < h + 20;
      });
    }
  };
  return C;
})();

/* ═════════ حفلة الرقص: موسيقى مرحة من الهاتف على إيقاع السيارة ، وصور الأطفال ترقص فوق الفيديو ═════════
   السيارة ترقص على 120 نبضة في الدقيقة (نصف نبضة = 250ms) وترسل زمن رقصتها في إطار الحالة (k بوحدات 8ms) ،
   فنحسب متى بدأت الرقصة بساعة الهاتف ونضبط الموسيقى والحركة على الشاشة عليه. الموسيقى مؤلَّفة هنا بالكامل (بلا ملفات). */
const Party = (function () {
  const P = { on: false, have: false, t0: 0, lastK: -1, wrap: 0, next: 0, lastJ: 0, phAt: 0, actx: null, master: null, noise: null, timer: 0, flash: 0 };
  const el = $('#party'), cv = $('#cvParty'), faces = $('#pFaces'), dancer = $('#pDancer'), cap = $('#pCap'), btn = $('#btnMusic');
  const STEP = 250;                                             // ثُمن مازورة = نصف نبضة (ms)

  /* اللحن: أرقام نغمات MIDI لكل ثُمن (0 = سكوت) ، مقطعان A وB كلٌّ منهما أربع مازورات ؛ والجهير أرباع */
  const MEL = [
    [[76, 79, 81, 79, 76, 72, 74, 76], [79, 79, 81, 84, 83, 81, 79, 0], [76, 79, 81, 79, 76, 72, 74, 76], [74, 76, 74, 72, 72, 0, 0, 0]],
    [[84, 83, 81, 79, 81, 79, 76, 79], [77, 81, 79, 77, 76, 74, 72, 0], [84, 83, 81, 79, 81, 83, 84, 88], [86, 84, 83, 79, 84, 0, 0, 0]]
  ];
  const BASS = [
    [[48, 43, 48, 43], [41, 48, 43, 47], [45, 52, 45, 52], [43, 50, 48, 43]],
    [[45, 52, 45, 52], [41, 48, 43, 43], [45, 52, 41, 48], [43, 47, 48, 48]]
  ];

  const VOL = 0.9;                                              // مستوى الموسيقى (بعده ضاغط يرفع الصوت الخافت دون تشويه)
  P.unlock = function () {                                      // تُستدعى من لمسة المستخدم (المتصفح لا يسمح بالصوت قبلها)
    try {
      if (!P.actx) {
        const AC = window.AudioContext || window.webkitAudioContext;
        if (!AC) return;
        P.actx = new AC();
        const comp = P.actx.createDynamicsCompressor();
        comp.threshold.value = -20; comp.knee.value = 12; comp.ratio.value = 4; comp.attack.value = 0.004; comp.release.value = 0.15;
        P.master = P.actx.createGain(); P.master.gain.value = prefs.music ? VOL : 0;
        P.master.connect(comp); comp.connect(P.actx.destination);
        const n = P.actx.createBuffer(1, P.actx.sampleRate, P.actx.sampleRate), d = n.getChannelData(0);
        for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
        P.noise = n;
        if (Family.loaded) P.preload();
      }
      if (P.actx.state === 'suspended') P.actx.resume();
    } catch (e) { P.actx = null; }
  };
  P.state = function () { return P.actx ? P.actx.state : 'none'; };
  /* أول لمسة في أي مكان تُجهّز الصوت ، فتعمل الموسيقى حتى لو بدأت الرقصة من زر السيارة */
  document.addEventListener('pointerdown', function first() { P.unlock(); if (P.actx) document.removeEventListener('pointerdown', first, true); }, true);

  function tone(type, midi, t, dur, vol) {
    const a = P.actx, o = a.createOscillator(), g = a.createGain();
    o.type = type; o.frequency.value = 440 * Math.pow(2, (midi - 69) / 12);
    g.gain.setValueAtTime(0.0001, t); g.gain.linearRampToValueAtTime(vol, t + 0.012); g.gain.exponentialRampToValueAtTime(0.0008, t + dur);
    o.connect(g); g.connect(P.master); o.start(t); o.stop(t + dur + 0.03);
  }
  function kick(t) {
    const a = P.actx, o = a.createOscillator(), g = a.createGain();
    o.frequency.setValueAtTime(150, t); o.frequency.exponentialRampToValueAtTime(46, t + 0.12);
    g.gain.setValueAtTime(0.8, t); g.gain.exponentialRampToValueAtTime(0.001, t + 0.18);
    o.connect(g); g.connect(P.master); o.start(t); o.stop(t + 0.2);
    hiss(t, 0.018, 1500, 0.3);                                  // «نقرة» تسمعها سماعة الهاتف الصغيرة (لا تُخرج الترددات المنخفضة)
  }
  function jingle() {                                           // أربع نغمات فور بدء الرقص: الصوت يعمل
    if (!P.actx || P.actx.state !== 'running' || !prefs.music) return;
    const t = P.actx.currentTime + 0.05;
    [72, 76, 79, 84].forEach(function (m, i) { tone('square', m, t + i * 0.11, 0.16, 0.13); });
  }
  function hiss(t, dur, hp, vol) {
    const a = P.actx, s = a.createBufferSource(), f = a.createBiquadFilter(), g = a.createGain();
    s.buffer = P.noise; f.type = 'highpass'; f.frequency.value = hp;
    g.gain.setValueAtTime(vol, t); g.gain.exponentialRampToValueAtTime(0.001, t + dur);
    s.connect(f); f.connect(g); g.connect(P.master); s.start(t, Math.random() * 0.5); s.stop(t + dur + 0.02);
  }
  /* ── صوت حماسي بعد لفّة ناجحة: بوق قصير ثم هتاف جمهور وصفّارة (مؤلَّف هنا ، بلا ملفات) ؛ يتبع زر الصوت ── */
  function brass(midi, t, dur, vol) {
    const a = P.actx, o = a.createOscillator(), f = a.createBiquadFilter(), g = a.createGain();
    o.type = 'sawtooth'; o.frequency.value = 440 * Math.pow(2, (midi - 69) / 12);
    f.type = 'lowpass'; f.Q.value = 2;                          // مرشّح ينفتح مع النفخة: صوت نحاسي
    f.frequency.setValueAtTime(900, t); f.frequency.linearRampToValueAtTime(3400, t + 0.05); f.frequency.exponentialRampToValueAtTime(1500, t + dur);
    g.gain.setValueAtTime(0.0001, t); g.gain.linearRampToValueAtTime(vol, t + 0.02);
    g.gain.setValueAtTime(vol * 0.85, t + dur * 0.6); g.gain.exponentialRampToValueAtTime(0.0008, t + dur);
    o.connect(f); f.connect(g); g.connect(P.master); o.start(t); o.stop(t + dur + 0.03);
  }
  function crowd(t, dur, vol) {                                 // ضجيج بنطاق أصوات الناس ، يعلو ثم يخفت ، ويرتجف كأنه «هييه!»
    const a = P.actx, s = a.createBufferSource(), f = a.createBiquadFilter(), g = a.createGain(), lfo = a.createOscillator(), lg = a.createGain();
    s.buffer = P.noise; s.loop = true;
    f.type = 'bandpass'; f.frequency.value = 1500; f.Q.value = 0.8;
    lfo.frequency.value = 6.5; lg.gain.value = 450; lfo.connect(lg); lg.connect(f.frequency);
    g.gain.setValueAtTime(0.0001, t); g.gain.linearRampToValueAtTime(vol, t + 0.22);
    g.gain.setValueAtTime(vol, t + dur * 0.45); g.gain.exponentialRampToValueAtTime(0.001, t + dur);
    s.connect(f); f.connect(g); g.connect(P.master);
    s.start(t, Math.random() * 0.5); s.stop(t + dur + 0.05); lfo.start(t); lfo.stop(t + dur + 0.05);
  }
  function whistle(t, vol) {                                    // صفّارة إعجاب صاعدة
    const a = P.actx, o = a.createOscillator(), g = a.createGain();
    o.type = 'sine';
    o.frequency.setValueAtTime(1500, t); o.frequency.exponentialRampToValueAtTime(2700, t + 0.18);
    o.frequency.setValueAtTime(2000, t + 0.24); o.frequency.exponentialRampToValueAtTime(3100, t + 0.5);
    g.gain.setValueAtTime(0.0001, t); g.gain.linearRampToValueAtTime(vol, t + 0.03);
    g.gain.setValueAtTime(0.0001, t + 0.2); g.gain.linearRampToValueAtTime(vol, t + 0.26); g.gain.exponentialRampToValueAtTime(0.0008, t + 0.55);
    o.connect(g); g.connect(P.master); o.start(t); o.stop(t + 0.6);
  }
  const FANFARE = [                                             // [نغمة MIDI ، بعد كم ثانية ، المدة] ؛ الأخيرة تُعزف مع تآلفها
    [[67, 0, 0.13], [72, 0.15, 0.6]],                                                      // تا-دا!
    [[72, 0, 0.1], [76, 0.1, 0.1], [79, 0.2, 0.1], [84, 0.3, 0.6]],                          // صعود سريع
    [[72, 0, 0.1], [74, 0.11, 0.1], [76, 0.22, 0.1], [79, 0.33, 0.16], [76, 0.52, 0.1], [84, 0.64, 0.6]]
  ];
  /* ── صوت بشري يشجّع السائق باسم دلعه: تسجيلات العائلة (Family.cheers) إن وُجد منها ما يناسب السائق واللغة ،
        وإلا صوت الهاتف المدمج (عامية مصرية أو إنجليزية حسب لغة التطبيق) ── */
  const REC = {}, NPH = 8;                                      // التسجيلات بعد فكّها: { b ، g (تعلية حتى ذروة 0.9) ، off (بعد الصمت الأول) }
  let lastRec = '', lastPh = 0;
  function recs() {
    const kid = prefs.kid, lang = I18n.lang;
    return Family.cheers.filter(function (c) { return (!c.lang || c.lang === lang) && (kid ? !c.kid || c.kid === kid : !c.kid); });
  }
  function decode(f) {
    if (REC[f] || !P.actx) return;
    REC[f] = 'loading';
    fetch(Family.url(f)).then(function (r) { if (!r.ok) throw new Error(); return r.arrayBuffer(); })
      .then(function (ab) { return new Promise(function (res, rej) { P.actx.decodeAudioData(ab, res, rej); }); })
      .then(function (b) {
        const d = b.getChannelData(0);
        let pk = 0, st = -1;
        for (let i = 0; i < d.length; i++) { const a = Math.abs(d[i]); if (a > pk) pk = a; if (st < 0 && a > 0.04) st = i; }
        REC[f] = { b: b, g: pk > 0.01 ? Math.min(6, 0.9 / pk) : 1, off: Math.max(0, st / b.sampleRate - 0.03) };
      })
      .catch(function () { delete REC[f]; });
  }
  P.preload = function () { if (P.actx) Family.cheers.forEach(function (c) { decode(c.f); }); };
  function playRec(t) {
    const all = recs().filter(function (c) { return REC[c.f] && REC[c.f].b; });
    if (!all.length) return false;
    const pool = all.length > 1 ? all.filter(function (c) { return c.f !== lastRec; }) : all;
    const c = pool[Math.floor(Math.random() * pool.length)], e = REC[c.f];
    lastRec = c.f;
    const s = P.actx.createBufferSource(), g = P.actx.createGain();
    s.buffer = e.b; g.gain.value = e.g;
    s.connect(g); g.connect(P.master); s.start(t, e.off);
    return true;
  }
  function voiceOf(lang) {
    const vs = window.speechSynthesis.getVoices() || [], want = lang === 'ar' ? ['ar-eg', 'ar'] : ['en-us', 'en-gb', 'en'];
    for (let i = 0; i < want.length; i++) {
      for (let j = 0; j < vs.length; j++) if ((vs[j].lang || '').replace('_', '-').toLowerCase().indexOf(want[i]) === 0) return vs[j];
    }
    return null;
  }
  function speak() {
    if (!window.speechSynthesis || !window.SpeechSynthesisUtterance) return false;
    const lang = I18n.lang, k = Family.cur();
    let n = 1 + Math.floor(Math.random() * NPH);
    if (n === lastPh) n = n % NPH + 1;                          // لا تتكرر العبارة نفسها مرتين متتاليتين
    lastPh = n;
    const u = new SpeechSynthesisUtterance(tr('cheer.' + n, k ? Family.nick(k) : tr('cheer.champ')));
    const v = voiceOf(lang);
    if (v) u.voice = v;
    u.lang = v ? v.lang : (lang === 'ar' ? 'ar-EG' : 'en-US');
    u.pitch = 1.3; u.rate = 1.1; u.volume = 1;                   // أعلى نبرة وأسرع قليلًا: حماس
    try { window.speechSynthesis.cancel(); window.speechSynthesis.speak(u); } catch (e) { return false; }
    return true;
  }
  if (window.speechSynthesis) {                                  // أندرويد يجهّز قائمة الأصوات متأخرًا
    try { window.speechSynthesis.getVoices(); window.speechSynthesis.addEventListener('voiceschanged', function () { window.speechSynthesis.getVoices(); }); } catch (e) { /* */ }
  }

  /* بعد لفّة ناجحة: بوق قصير ، وصوت يشجّع السائق ، وجمهور خفيف خلفه. يُرجع true إن عُزف شيء */
  P.cheer = function () {
    if (!prefs.music) return false;
    P.unlock();
    if (!P.actx || P.actx.state !== 'running') return false;
    P.preload();
    const t = P.actx.currentTime + 0.04, f = FANFARE[Math.floor(Math.random() * FANFARE.length)], last = f[f.length - 1];
    f.forEach(function (n) { brass(n[0], t + n[1], n[2], 0.11); });
    brass(last[0] - 5, t + last[1], last[2], 0.06);             // التآلف الكبير تحت النغمة الأخيرة
    brass(last[0] - 8, t + last[1], last[2], 0.06);
    const voice = playRec(t + last[1]) || speak();              // التسجيل يبدأ مع النغمة الأخيرة ، وصوت الهاتف يتأخر وحده قليلًا
    crowd(t + last[1] * 0.5, 1.6, voice ? 0.2 : 0.42);          // الجمهور أخفض حين يتكلم أحد
    if (!voice) whistle(t + last[1] + 0.15, 0.08);
    return true;
  };

  function step(i, tMs) {                                       // الثُّمن رقم i منذ بداية الرقصة
    const a = P.actx, t = a.currentTime + (tMs - now()) / 1000;
    if (t < a.currentTime - 0.03) return;                       // فات وقته
    const bar = Math.floor(i / 8) % 8, sec = bar < 4 ? 0 : 1, b = bar % 4, s = i % 8;
    const m = MEL[sec][b][s];
    if (m) tone('square', m, t, MEL[sec][b][s + 1] === 0 ? 0.42 : 0.2, 0.12);
    if (!(s & 1)) {
      const bs = BASS[sec][b][s >> 1];
      tone('triangle', bs, t, 0.4, 0.22);                       // الجهير للسماعات الكبيرة
      tone('square', bs + 12, t, 0.3, 0.05);                    // وصداه أعلى بثُمن: تسمعه سماعة الهاتف
    }
    if (s === 0 || s === 4) kick(t);
    if (s === 2 || s === 6) hiss(t, 0.15, 1300, 0.36);
    hiss(t, 0.035, 7000, s & 1 ? 0.09 : 0.05);
  }
  function sched() {                                            // كل 50ms: نجدول نغمات الـ300ms القادمة
    if (!P.on || !P.have || !P.actx || !prefs.music || P.actx.state !== 'running') return;
    const t = now();
    let i = Math.max(P.next, Math.ceil((t - P.t0) / STEP));
    for (; P.t0 + i * STEP < t + 300; i++) step(i, P.t0 + i * STEP);
    P.next = i;
  }

  /* متى بدأت رقصة السيارة بساعة الهاتف؟ كل إطار يعطي تقديرًا = لحظة وصوله − زمن الرقصة فيه ؛ والتأخير يجعله متأخرًا دائمًا ،
     فأصغر تقدير هو الأدق ، ونسمح بانجراف بطيء لأن ساعتي الأردوينو والهاتف تختلفان قليلًا */
  function clock() {
    if (T.k < 0) return;
    if (P.lastK >= 0 && T.k < P.lastK) {
      if (P.lastK - T.k > 32768) P.wrap++;                     // التفاف العدّاد (كل 9 دقائق تقريبًا)
      else { P.have = false; P.wrap = 0; P.next = 0; }          // رقصة جديدة بدأت (اختيار مقطع آخر)
    }
    P.lastK = T.k;
    const est = T.at - (T.k + P.wrap * 65536) * 8 - 25;
    if (!P.have) { P.t0 = est; P.have = true; P.phAt = 0; }
    else if (est < P.t0) P.t0 = est;
    else P.t0 += (est - P.t0) * 0.02;
  }
  function phase() {                                            // حركة الصور على الشاشة على الإيقاع نفسه
    const t = now();
    if (!P.have || t - P.phAt < 3000) return;
    P.phAt = t;
    el.style.setProperty('--ph', (-((t - P.t0) % 1000)).toFixed(0) + 'ms');
  }
  function caption(text) { cap.textContent = text; cap.classList.remove('on'); void cap.offsetWidth; cap.classList.add('on'); }

  function showBtn() {
    btn.classList.toggle('on', !!prefs.music);
    btn.firstElementChild.firstElementChild.setAttribute('href', prefs.music ? '#i-music' : '#i-mute');
    btn.setAttribute('aria-label', tr(prefs.music ? 'dance.music.off' : 'dance.music.on'));
  }
  P.toggleMusic = function () {
    prefs.music = !prefs.music; savePrefs();
    if (prefs.music) P.unlock();
    if (P.master) P.master.gain.setTargetAtTime(prefs.music ? VOL : 0, P.actx.currentTime, 0.03);
    showBtn();
    if (prefs.music && P.on) jingle();
  };
  btn.addEventListener('click', function () {
    if (prefs.music && P.state() !== 'running') { P.unlock(); setTimeout(jingle, 120); return; }   // الصوت لم يُفتح بعد: نفتحه بدل الإطفاء
    P.toggleMusic(); UI.modes();
  });
  I18n.hooks.push(showBtn);

  /* صور الأطفال وصورة الحفلة الشفافة */
  P.faces = function () {
    faces.textContent = '';
    const POS = [[3, 21], [77, 23], [5, 52], [75, 54]];          // تحت الشريط العلوي وفوق أزرار الفيديو
    Family.kids.slice(0, 4).forEach(function (k, i) {
      const im = mk('img'); im.src = Family.url(k.img); im.alt = '';
      im.style.left = POS[i][0] + '%'; im.style.top = POS[i][1] + '%';
      im.style.animationDelay = i % 2 ? 'calc(var(--ph, 0ms) - 500ms)' : 'var(--ph, 0ms)';
      faces.appendChild(im);
    });
    if (Family.dancer) { dancer.src = Family.url(Family.dancer); dancer.hidden = false; }
    else { dancer.hidden = true; dancer.removeAttribute('src'); }
  };

  function start() {
    P.on = true; P.have = false; P.lastK = -1; P.wrap = 0; P.next = 0; P.lastJ = 0;
    clearTimeout(P.flash);
    el.hidden = false; faces.hidden = false; btn.hidden = false; showBtn();
    P.faces();                                                  // تعيد إظهار صورة الحفلة إن أخفاها الترحيب
    Confetti.start(cv);
    clearInterval(P.timer); P.timer = setInterval(sched, 50);
    setTimeout(jingle, 60);
  }
  function stop() {
    P.on = false; el.hidden = true; btn.hidden = true;
    clearInterval(P.timer); Confetti.stop(cv);
  }
  P.update = function () {                                      // مع كل إطار حالة
    const want = T.m === 5 && Link.state === 'ok';
    if (want !== P.on) { if (want) start(); else stop(); }
    if (!P.on) return;
    clock();
    if (T.j && T.j !== P.lastJ) { P.lastJ = T.j; if (DANCES[T.j]) caption(tr(DANCES[T.j])); }
    phase();
  };
  /* ترحيب قصير (اختيار السائق): زينة فوق الفيديو لثانيتين */
  P.burst = function () {
    if (P.on) { Confetti.burst(cv, 60); return; }
    el.hidden = false; faces.hidden = true; dancer.hidden = true;
    Confetti.burst(cv, 70);
    clearTimeout(P.flash);
    P.flash = setTimeout(function () { if (!P.on) { el.hidden = true; Confetti.stop(cv); } }, 2600);
  };
  return P;
})();
