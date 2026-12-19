#!/usr/bin/env python3
"""
check_i18n.py — فحص الترجمة قبل كل بناء (يستدعيه build_app.py ويفشل البناء عند أي خطأ).

يتحقق من:
  1) القاموسان (الإنجليزية والعربية) بالمفاتيح نفسها وبالأقواس {0} {1} نفسها ، ولا قيمة فارغة.
  2) كل مفتاح يستعمله الكود أو الصفحة موجود في القاموس (والنص الثابت في body.html يأخذه build_app.py من القاموس عند البناء).
  3) لا نصّ عربي مكتوب داخل الكود أو الصفحة (كل النصوص تمرّ من القاموس) ؛ التعليقات مستثناة.
مفاتيح القاموس غير المستعملة تُطبع كتحذير فقط.

الاستعمال:  python3 check_i18n.py
"""
import html.parser, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'src')
JS = os.path.join(SRC, 'js')
DICT_FILE = os.path.join(JS, '01-i18n-dict.js')
AR = re.compile('[؀-ۿݐ-ݿﭐ-﷿ﹰ-﻿]')
PH = re.compile(r'\{(\d+)\}')


def read(p):
    with open(p, encoding='utf-8') as f:
        return f.read()


# ───────────────────────── تحميل القاموس ─────────────────────────
def load_dict():
    """يرجع (I18N, LANGS). يشغّل ملف القاموس الحقيقي بـ node إن وُجد ، وإلا يحلّله بتعبير نمطي."""
    src = read(DICT_FILE)
    try:
        # البرنامج يُمرَّر عبر stdin (لا حدّ لطول سطر الأوامر في ويندوز) ، والترميز UTF-8 صراحةً مهما كانت لغة النظام
        r = subprocess.run(['node'], input=src + '\nprocess.stdout.write(JSON.stringify({I18N, LANGS}));',
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8', errors='replace', timeout=20)
        if r.returncode == 0:
            o = json.loads(r.stdout)
            return o['I18N'], o['LANGS']
    except (OSError, subprocess.SubprocessError, ValueError):
        pass
    # بديل بلا node: القاموس كله نصوص بين علامتي تنصيص مفردتين
    I18N, cur = {}, None
    for line in src.splitlines():
        m = re.match(r'^  ([a-z]{2}): \{\s*$', line)
        if m:
            cur = m.group(1); I18N[cur] = {}; continue
        if cur and re.match(r'^  \},?\s*$', line):
            cur = None; continue
        if cur:
            for k, v in re.findall(r"'((?:[^'\\]|\\.)*)'\s*:\s*'((?:[^'\\]|\\.)*)'", line):
                I18N[cur][k] = v.replace("\\'", "'").replace('\\\\', '\\')
    LANGS = {}
    for code, name, d in re.findall(r"([a-z]{2}):\s*\{\s*name:\s*'([^']+)',\s*dir:\s*'(ltr|rtl)'", src):
        LANGS[code] = {'name': name, 'dir': d}
    return I18N, LANGS


# ───────────────────────── قراءة الجافاسكربت بلا تعليقات ─────────────────────────
def scan_js(text):
    """يرجع (كود بلا تعليقات مع إبقاء السطور ، قائمة [(رقم السطر ، نص السلسلة)])."""
    out, strs = [], []
    i, n, line = 0, len(text), 1
    while i < n:
        c = text[i]
        if c == '/' and text[i + 1:i + 2] == '/':                     # تعليق سطر
            while i < n and text[i] != '\n':
                i += 1
            continue
        if c == '/' and text[i + 1:i + 2] == '*':                     # تعليق كتلة
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            seg = text[i:j]
            out.append('\n' * seg.count('\n')); line += seg.count('\n'); i = j
            continue
        if c in '\'"`':
            q, j, buf, l0 = c, i + 1, [], line
            while j < n and text[j] != q:
                if text[j] == '\\':
                    buf.append(text[j:j + 2]); j += 2; continue
                if text[j] == '\n':
                    line += 1
                buf.append(text[j]); j += 1
            strs.append((l0, ''.join(buf)))
            out.append(text[i:j + 1]); i = j + 1
            continue
        if c == '\n':
            line += 1
        out.append(c); i += 1
    return ''.join(out), strs


class Collect(html.parser.HTMLParser):
    """يجمع من الصفحة: عناصر data-i18n ونصّها الثابت ، وسمات data-i18n-attr ، وكل النصوص (للفحص العربي)."""
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.stack, self.items, self.attrs, self.texts, self.attr_texts = [], [], [], [], []

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        for k, v in attrs:
            if v and k not in ('data-i18n', 'data-i18n-attr', 'data-i18n-args') and AR.search(v):
                self.attr_texts.append((self.getpos()[0], k, v))
        if 'data-i18n' in a:
            self.stack.append({'key': a['data-i18n'], 'args': a.get('data-i18n-args'), 'text': '', 'line': self.getpos()[0], 'tag': tag, 'depth': 0})
        elif self.stack:
            self.stack[-1]['depth'] += 1
        if 'data-i18n-attr' in a:
            self.attrs.append((self.getpos()[0], a['data-i18n-attr']))

    def handle_endtag(self, tag):
        if not self.stack:
            return
        top = self.stack[-1]
        if top['depth'] > 0:
            top['depth'] -= 1
        else:
            self.items.append(self.stack.pop())

    def handle_data(self, data):
        if AR.search(data):
            self.texts.append((self.getpos()[0], data.strip()))
        if self.stack and self.stack[-1]['depth'] == 0:
            self.stack[-1]['text'] += data


def fmt(s, args):
    for i, a in enumerate(args):
        s = s.replace('{%d}' % i, a)
    return s


# ───────────────────────── الفحص ─────────────────────────
def run(verbose=True):
    errors, warns = [], []
    I18N, LANGS = load_dict()
    langs = list(LANGS)
    if not langs or list(I18N) != langs:
        errors.append('اللغات في I18N (%s) لا تطابق LANGS (%s)' % (list(I18N), langs))
        return errors, warns, I18N, LANGS
    base = I18N[langs[0]]

    # 1) تطابق القواميس
    for code in langs[1:]:
        d = I18N[code]
        for k in sorted(set(base) - set(d)):
            errors.append('المفتاح %r ناقص في اللغة %s' % (k, code))
        for k in sorted(set(d) - set(base)):
            errors.append('المفتاح %r زائد في اللغة %s (غير موجود في %s)' % (k, code, langs[0]))
    for code in langs:
        for k, v in I18N[code].items():
            if not isinstance(v, str) or not v.strip():
                errors.append('قيمة فارغة: %s / %r' % (code, k))
            elif code in I18N and k in base and sorted(PH.findall(v)) != sorted(PH.findall(base[k])):
                errors.append('الأقواس {n} مختلفة بين %s و%s في %r' % (langs[0], code, k))
    if I18N.get('en') and I18N['en'].get('lang.aria') != I18N.get('ar', {}).get('lang.aria'):
        warns.append('lang.aria يُفترض أن يكون نفسه في اللغتين (ثنائي اللغة)')

    # 2) الصفحة: مفاتيح ونصوص ثابتة وعربي
    body = read(os.path.join(SRC, 'body.html'))
    page = re.sub(r'<!--.*?-->', lambda m: '\n' * m.group(0).count('\n'), body, flags=re.S)
    cp = Collect(); cp.feed(page)
    used = set()
    for it in cp.items:
        k = it['key']; used.add(k)
        if k not in base:
            errors.append('body.html:%d المفتاح %r غير موجود في القاموس' % (it['line'], k)); continue
        args = it['args'].split(',') if it['args'] is not None else []
        want = fmt(base[k], args)
        got = ' '.join(it['text'].split())
        if got != want and got != '':
            # ليس خطأ: build_app.py يضع نص القاموس مكانه عند البناء (القاموس هو المرجع الوحيد)
            warns.append('body.html:%d النص %r يختلف عن القاموس %r — سيُستعمل نص القاموس في الصفحة المبنية' % (it['line'], got, want))
    for line, spec in cp.attrs:
        for part in spec.split(';'):
            k = part.split(':', 1)[1] if ':' in part else ''
            used.add(k)
            if k not in base:
                errors.append('body.html:%d المفتاح %r (في data-i18n-attr) غير موجود' % (line, k))
    for line, t in cp.texts:
        errors.append('body.html:%d نص عربي مكتوب في الصفحة: %r' % (line, t[:40]))
    for line, k, v in cp.attr_texts:
        errors.append('body.html:%d سمة %s فيها عربي: %r' % (line, k, v[:40]))

    # 3) الجافاسكربت
    # أي سلسلة تطابق مفتاحًا تُحسب مستعملة (تشمل الجداول والتعبيرات الشرطية) ؛ والمفقود يُكشف من مواضع النداء الصريحة فقط
    # (المتبوعة بـ + هي بادئة مفتاح يركّبه الكود وتغطّيها قائمة العائلات أدناه)
    pat_tr = re.compile(r"""\b(?:tr|hasTr)\(\s*'([^']+)'(?!\s*\+)""")
    pat_tk = re.compile(r"""\btk\(\s*'[^']*'\s*,\s*'[^']*'\s*,\s*'([^']+)'(?!\s*\+)""")
    pat_k = re.compile(r"""\b(?:k|sec):\s*'([a-z0-9.]+)'""")
    for fn in sorted(os.listdir(JS)):
        if not fn.endswith('.js') or fn == os.path.basename(DICT_FILE):
            continue
        code, strs = scan_js(read(os.path.join(JS, fn)))
        for line, s in strs:
            if AR.search(s):
                errors.append('%s:%d نص عربي مكتوب في الكود: %r' % (fn, line, s[:40]))
            if s in base:
                used.add(s)
        for m in pat_tr.finditer(code):
            used.add(m.group(1))
        for m in pat_tk.finditer(code):
            used.add(m.group(1))
        for m in pat_k.finditer(code):
            used.add(m.group(1))
        for m in re.finditer(r"""dataset\.i18nAttr\s*=\s*'([^']+)'(?!\s*\+)""", code):
            for part in m.group(1).split(';'):
                if ':' in part:
                    used.add(part.split(':', 1)[1])
    # عائلات المفاتيح التي يركّبها الكود (بالرقم أو بالبادئة) ، ومعها أي مفتاح .h يطلبه hintOf
    fam = ['mode.%d.%s' % (m, x) for m in range(6) for x in 'nds'] + ['gear.%d' % i for i in range(3)] + \
          ['err.%d' % i for i in range(1, 9)] + ['err.timeout', 'err.n', 'err.view'] + ['v.q.%d' % i for i in range(4)] + \
          ['led.c%d' % i for i in range(8)] + ['zone.' + z for z in ('none', 'offline', 'noecho', 'stop', 'slow', 'free')] + \
          ['conn.ok', 'conn.lost', 'conn.connecting', 'dir.ahead', 'dir.r', 'dir.l', 'video.on', 'video.off'] + \
          ['%s.%s' % (a, x) for a in ('cal', 'rst') for x in ('t', 'h', 'b', 'go')] + ['cal.run'] + \
          ['cheer.%d' % i for i in range(1, 9)]
    for k in fam:
        used.add(k)
        if k not in base:
            errors.append('مفتاح مركّب يستعمله الكود غير موجود: %r' % k)
    for k in list(used):
        if k.startswith('p.') and not k.endswith('.h') and (k + '.h') in base:
            used.add(k + '.h')
    for k in sorted(used - set(base)):
        errors.append('الكود يستعمل المفتاح %r وهو غير موجود في القاموس' % k)
    for k in sorted(set(base) - used):
        warns.append('مفتاح غير مستعمل: %r' % k)
    return errors, warns, I18N, LANGS


def safe_console():
    """طرفية ويندوز قد لا تعرض العربية: نستبدل ما لا يُطبع بدل أن يتوقف البرنامج بخطأ"""
    for s in (sys.stdout, sys.stderr):
        try:
            s.reconfigure(errors='replace')
        except (AttributeError, ValueError):
            pass


def main():
    safe_console()
    errors, warns, I18N, LANGS = run()
    n = len(I18N[next(iter(I18N))]) if I18N else 0
    for w in warns:
        print('  تحذير:', w)
    for e in errors:
        print('  خطأ:', e)
    if errors:
        print('فحص الترجمة: فشل (%d خطأ)' % len(errors))
        return 1
    print('فحص الترجمة: سليم — %d مفتاحًا × %d لغة (%s)' % (n, len(LANGS), '، '.join(LANGS)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
