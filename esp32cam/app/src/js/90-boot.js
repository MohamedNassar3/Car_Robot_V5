/* ═════════ التشغيل: ربط الأزرار والحلقات ═════════ */
const Boot = {
  active: true, locked: 0, phase: 'wait', el: $('#boot'),                  // phase: wait ← help ← ok
  render: function () {
    const ph = Boot.phase;
    $('#bootT').textContent = tr(ph === 'ok' ? 'boot.done' : ph === 'help' ? 'boot.fail.t' : 'boot.t');
    $('#bootP').textContent = ph === 'ok' ? '' : tr(ph === 'help' ? 'boot.fail.p' : 'boot.p');
    $('#bootHelp').hidden = ph !== 'help'; $('#bootSkip').hidden = ph !== 'help';
    const o = I18n.other(), b = $('#bootLang');                            // الزر يعرض اللغة الأخرى باسمها هي
    b.textContent = LANGS[o].name; b.lang = o; b.hidden = ph === 'ok';
  },
  lock: function () {
    if (!Boot.active || Boot.locked) return;
    Boot.locked = now(); Boot.phase = 'ok'; Boot.render();
    setTimeout(Boot.hide, 750);
  },
  hide: function () {
    if (!Boot.active) return;
    Boot.active = false; Boot.el.classList.add('gone');
    setTimeout(function () { Boot.el.hidden = true; }, 600);
    Family.welcome();                                                      // «من سيقود اليوم؟» إن كانت صور الأطفال جاهزة
  },
  help: function () {
    if (!Boot.active || Boot.locked) return;
    Boot.phase = 'help'; Boot.render();
  }
};
I18n.hooks.push(Boot.render);
setTimeout(Boot.help, 4500);
$('#bootSkip').addEventListener('click', Boot.hide);
$('#bootLang').addEventListener('click', function () { I18n.set(I18n.other()); });

/* أزرار الواجهة */
document.addEventListener('contextmenu', function (e) { e.preventDefault(); });      // الضغط الطويل على العصا أو الفيديو لا يفتح قائمة المتصفح
$('#estop').addEventListener('pointerdown', function (e) { Safety.stop(); e.preventDefault(); });
$('#estop').addEventListener('click', function (e) { if (e.detail === 0) Safety.stop(); });      // لوحة المفاتيح وقارئ الشاشة
$$('#gear button').forEach(function (b) { b.addEventListener('click', function () { Drive.setGear(+b.dataset.g); }); });
$('#qL').addEventListener('click', function () { Turn.by(-90); });
$('#qR').addEventListener('click', function () { Turn.by(90); });
$('#qU').addEventListener('click', function () { Turn.by(180); });
(function () {
  const b = $('#btnFs');
  if (!document.documentElement.requestFullscreen) { b.hidden = true; return; }
  b.addEventListener('click', async function () {
    try {
      if (document.fullscreenElement) await document.exitFullscreen();
      else {
        await document.documentElement.requestFullscreen();
        if (screen.orientation && screen.orientation.lock) screen.orientation.lock('landscape').catch(function () { /* */ });
      }
    } catch (e) { toast(tr('toast.fs'), 'err'); }
  });
})();

/* مزامنة الجهاز عند الاتصال (وعند كل عودة بعد انقطاع) */
let syncing = false;
async function enableTelemetry() {
  if (!VIEWER) {                                                           // المشاهد لا يغيّر معدّل القراءات: يسأل عن الحالة بنفسه (أدناه)
    try { await Cmd.send(16, { D1: 5, D2: prefs.telem || 20 }, { tries: 3, timeout: 1200 }); } catch (e) { /* يعيد المؤقّت المحاولة */ }
  }
  Link.push('{"N":19}');
}
async function sync() {
  if (syncing) return;
  syncing = true;
  try {
    if (!Video.alive) Video.start();
    Video.quality(prefs.vq);
    try {
      const i = await Cmd.send(12, { D1: 1 }, { tries: 3, timeout: 1200 });
      INFO.ok = true; INFO.noFw = false; INFO.name = i.I; INFO.ver = i.V; INFO.proto = i.W; INFO.gyro = i.G; INFO.sonar = i.U; INFO.drops = i.X;
    } catch (e) { INFO.ok = false; INFO.noFw = true; }
    await enableTelemetry();
    if (!VIEWER) await Settings.readGuard();
    if (!Family.loaded) Family.load();                                     // صور الأطفال من ذاكرة الروبوت (مرة واحدة) ، وللمشاهد أسماء الوجوه
  } finally { syncing = false; UI.alerts(); UI.modes(); }
}
Link.onHdr = Notice.hdr;
Link.onDenied = function () {                                               // التطبيق نفسه رُفض: مفتاحه لا يطابق كلمة سر الروبوت
  if (VIEWER || Link.deniedToast) return;
  Link.deniedToast = true; toast(tr('toast.appkey'), 'err');
};
Link.onReset = function () { RoomMap.reset(); Faces.reset(); };
Link.onState = function (s) {
  UI.conn(s);
  RoomMap.link(s);
  Faces.link(s);
  if (s === 'ok') { Boot.lock(); sync(); }
  else if (s === 'lost') { Drive.release(); Cmd.cancelAll('timeout'); Radar.busy = false; Turn.busy = false; UI.radar(); UI.turning(); }
};

/* المشاهد: إن لم تصل قراءات (التطبيق غير متصل فلا بثّ للحالة) يسأل عن الحالة بنفسه نحو 4 مرات/ث */
if (VIEWER) setInterval(function () {
  if (Link.state === 'ok' && !document.hidden && !Tele.fresh(350)) Link.push('{"N":19}');
}, 250);

/* حارس دوري: إن سكتت القراءات (مثلًا أُعيد تشغيل الأردوينو) نعيد تفعيلها */
let keepBusy = false;
setInterval(function () {
  if (Link.state !== 'ok' || document.hidden) return;
  if (!VIEWER && !Tele.fresh(1800) && !keepBusy) {
    keepBusy = true;
    enableTelemetry().then(function () { return Settings.readGuard(); }).then(function () { keepBusy = false; });
  } else if (INFO.noFw && Tele.fresh(1800)) sync();
  UI.alerts();
}, 1000);

/* الصفحة تُخفى (الشاشة تُطفأ أو تطبيق آخر): تتوقف القيادة اليدوية ويتوقف الاتصال ، أما الأوضاع الذاتية (رقص ، تجنّب…) فتكمل.
   تعود: نستأنف. وزر «إيقاف» وحده يلغي كل شيء */
document.addEventListener('visibilitychange', function () {
  if (document.hidden) { Safety.soft(); setTimeout(function () { if (document.hidden) Link.pause(); }, 400); }
  else Link.resume();
});
window.addEventListener('pagehide', function () {
  if (VIEWER) return;                                                      // مشاهد أغلق صفحته: لا يوقف قيادة التطبيق
  try { navigator.sendBeacon(BASE + '/api/x?s=' + Link.since + KQ, '{"N":101}'); } catch (e) { /* */ }
});
window.addEventListener('resize', function () { Scope.dirty = true; HeadPad.layout(); });

/* حلقة الرسم */
let lastTs = 0;
function frame(ts) {
  requestAnimationFrame(frame);
  const dt = Math.min(100, ts - (lastTs || ts)); lastTs = ts;
  if (document.hidden) return;
  Keys.pad(dt);
  Scope.tick(dt);
  Confetti.frame(dt);
  if (Boot.active) Scope.drawBoot($('#cvBoot'), Boot.locked);
  if (Scope.dirty) {
    Scope.dirty = false;
    Scope.draw($('#cvMini'), false);
  }
  RoomMap.frame();
  Faces.frame();
}

/* انطلاق */
I18n.init();                                                  // اللغة ← كل النصوص واتجاه الصفحة ، قبل أي رسم
$('#app').dataset.lefty = prefs.lefty ? '1' : '0';
$('#app').dataset.role = VIEWER ? 'viewer' : 'app';           // المتصفح يشاهد فقط (style.css يخفي أدوات التحكم)
if (VIEWER) {
  const oldApp = /NassarCarApp\//.test(navigator.userAgent);   // التطبيق 1.2 وما قبله: بلا مفتاح ، فيشاهد فقط
  $('#viewHint').dataset.i18n = oldApp ? 'view.oldapp' : 'view.hint';
  $('#viewLang').addEventListener('click', function () { I18n.set(I18n.other()); });
  const lang = function () { const o = I18n.other(), b = $('#viewLang'); b.textContent = LANGS[o].name; b.lang = o; };
  I18n.hooks.push(lang); lang(); I18n.apply();
}
UI.gear(); HeadPad.layout(); UI.radar(); UI.conn('connecting');
requestAnimationFrame(frame);
Link.start();
window.__nassar = { Link: Link, Cmd: Cmd, T: T, G: G, INFO: INFO, Drive: Drive, Head: Head, Radar: Radar, prefs: prefs, I18n: I18n, tr: tr, UI: UI, Settings: Settings, Sheets: Sheets,
                    Family: Family, Party: Party, Notice: Notice, RoomMap: RoomMap, Faces: Faces, Video: Video };   // للاختبار الآلي
