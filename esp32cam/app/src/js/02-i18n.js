/* ═════════ الترجمة: اللغة الحالية ودالة النص ═════════
   tr('مفتاح', a, b) يُرجع نص اللغة الحالية (وإلا الإنجليزية ، وإلا المفتاح نفسه) ويضع a و b مكان {0} و{1}.
   عناصر الصفحة تُترجم وحدها بالسمات:
       data-i18n="مفتاح"      data-i18n-args="45"      data-i18n-attr="aria-label:مفتاح;title:مفتاح"
   وما يتغيّر نصّه بحسب الحالة (الفيديو ، التنبيهات ، الضبط ، شاشة الاتصال) يسجّل دالة في I18n.hooks تعيد رسمه عند تبديل اللغة.
   الإنجليزية افتراضية دائمًا ولا نخمّن لغة الهاتف ؛ الاختيار يُحفظ في هذا الهاتف. */
const I18n = { lang: 'en', hooks: [] };

function tr(key) {
  const d = I18N[I18n.lang];
  const s = d && d[key] !== undefined ? d[key] : I18N.en[key];
  if (s === undefined) return key;
  if (arguments.length < 2) return s;
  const a = arguments;
  return s.replace(/\{(\d)\}/g, function (m, i) { return a[+i + 1] === undefined ? m : a[+i + 1]; });
}
function hasTr(key) { return I18N.en[key] !== undefined; }

function trEl(el) {
  const a = el.dataset.i18nArgs;
  return a === undefined ? tr(el.dataset.i18n) : tr.apply(null, [el.dataset.i18n].concat(a.split(',')));
}
function trAttrs(el) {
  el.dataset.i18nAttr.split(';').forEach(function (p) {
    const i = p.indexOf(':');
    if (i > 0) el.setAttribute(p.slice(0, i), tr(p.slice(i + 1)));
  });
}
/* عنصر نصّه مفتاح ترجمة (args نص يُفصل بفواصل إن تعدّدت القيم) ، وسماته المترجمة اختياريًا */
function tk(tag, cls, key, args, attrs) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  e.dataset.i18n = key;
  if (args !== undefined && args !== null) e.dataset.i18nArgs = String(args);
  e.textContent = trEl(e);
  if (attrs) { e.dataset.i18nAttr = attrs; trAttrs(e); }
  return e;
}

I18n.fill = function (root) {
  $$('[data-i18n]', root).forEach(function (el) { el.textContent = trEl(el); });
  $$('[data-i18n-attr]', root).forEach(trAttrs);
};
I18n.apply = function () {
  const de = document.documentElement;
  de.lang = I18n.lang; de.dir = LANGS[I18n.lang].dir;
  document.title = tr('title');
  I18n.fill(document);
  I18n.hooks.forEach(function (f) { try { f(); } catch (e) { if (window.console) console.error(e); } });
};
I18n.set = function (lang) {
  if (!LANGS[lang] || lang === I18n.lang) return;
  I18n.lang = lang; prefs.lang = lang; savePrefs();
  I18n.apply();
};
I18n.other = function () { return I18n.lang === 'en' ? 'ar' : 'en'; };
/* عند الانطلاق: ‎?lang=ar‎ في العنوان يغلب المحفوظ ويُحفظ ؛ وأي قيمة غير معروفة تعود إلى الإنجليزية */
I18n.init = function () {
  const q = Q.get('lang');
  if (q && LANGS[q] && prefs.lang !== q) { prefs.lang = q; savePrefs(); }
  I18n.lang = LANGS[prefs.lang] ? prefs.lang : 'en';
  prefs.lang = I18n.lang;
  I18n.apply();
};
