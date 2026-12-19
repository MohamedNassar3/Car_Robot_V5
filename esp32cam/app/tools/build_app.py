#!/usr/bin/env python3
"""
build_app.py — يجمع مصدر التطبيق (src/) في صفحة واحدة index.html ، ثم يحوّلها إلى app_page.h (gzip داخل مصفوفة C)
ليضمّها ESP32 داخل برنامجه ويقدّمها على العنوان  http://192.168.4.1/

الاستعمال (من أي مجلد):
    python3 build_app.py                 # يبني ../index.html و ../../NASSAR_CAR_ESP32/app_page.h
    python3 build_app.py --out DIR      # يضع index.html و app_page.h في DIR

لا يحتاج أي مكتبات خارجية.
"""
import argparse, glob, gzip, hashlib, html, io, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)                       # .../app
SRC = os.path.join(APP, 'src')
sys.path.insert(0, HERE)
import check_i18n                                  # فحص الترجمة: يفشل البناء إن اختلّ القاموس

HEAD = """<!doctype html>
<html lang="{lang}" dir="{dir}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover">
<meta name="theme-color" content="#15101f">
<meta name="color-scheme" content="dark">
<meta name="mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<title>{title}</title>
<link rel="icon" href="data:,">
<style>
"""


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


LEAF_I18N = re.compile(r'<(\w+)\b([^>]*?\sdata-i18n="[^"]+"[^>]*)>([^<]*)</\1>')


def sync_static_texts(body, base):
    """النص الثابت لكل عنصر data-i18n في الصفحة يُؤخذ من القاموس الافتراضي (الإنجليزي) عند البناء ،
    فيكفي تعديل الكلمة في القاموس وحده (01-i18n-dict.js) دون البحث عنها في body.html."""
    def rep(m):
        tag, attrs, text = m.group(1), m.group(2), m.group(3)
        key = re.search(r'\sdata-i18n="([^"]+)"', attrs).group(1)
        if key not in base:                        # يبلّغ عنه فحص الترجمة
            return m.group(0)
        am = re.search(r'\sdata-i18n-args="([^"]*)"', attrs)
        want = check_i18n.fmt(base[key], am.group(1).split(',') if am else [])
        if ' '.join(html.unescape(text).split()) == want:
            return m.group(0)                      # مطابق أصلًا: نتركه حرفيًا كما هو
        lead, trail = text[:len(text) - len(text.lstrip())], text[len(text.rstrip()):]
        return '<%s%s>%s%s%s</%s>' % (tag, attrs, lead, html.escape(want, quote=False), trail, tag)
    return LEAF_I18N.sub(rep, body)


def build():
    errors, warns, I18N, LANGS = check_i18n.run()
    for w in warns:
        print('  تحذير (ترجمة):', w)
    if errors:
        for e in errors:
            print('  خطأ (ترجمة):', e)
        sys.exit('فشل فحص الترجمة (%d خطأ): أصلح القاموس ثم أعد البناء' % len(errors))
    default = next(iter(LANGS))                    # أول لغة في القاموس هي الافتراضية (الإنجليزية)
    head = (HEAD.replace('{lang}', default).replace('{dir}', LANGS[default]['dir'])
                .replace('{title}', html.escape(I18N[default]['title'])))
    css = read(os.path.join(SRC, 'style.css'))
    body = sync_static_texts(read(os.path.join(SRC, 'body.html')), I18N[default])
    js_files = sorted(glob.glob(os.path.join(SRC, 'js', '*.js')))
    js = '\n'.join(read(p) for p in js_files)
    if '</script' in js.lower():
        sys.exit('خطأ: النص </script داخل الجافاسكربت يكسر الصفحة')
    page = (head + css + '\n</style>\n</head>\n<body>\n' + body +
            '\n<script>\n(function () {\n\'use strict\';\n' + js + '\n})();\n</script>\n</body>\n</html>\n')
    return page


def c_array(data, name):
    out = []
    out.append('const uint8_t %s[] = {' % name)
    for i in range(0, len(data), 16):
        out.append('  ' + ', '.join('0x%02x' % b for b in data[i:i + 16]) + ',')
    out.append('};')
    return '\n'.join(out)


def gzip_bytes(raw):
    """ضغط gzip ثابت النتيجة (بلا تاريخ داخل الملف) ؛ يعمل مع بايثون 3.7 وما بعدها"""
    try:
        return gzip.compress(raw, compresslevel=9, mtime=0)
    except TypeError:                                  # بايثون أقدم من 3.8: لا يقبل mtime هنا
        buf = io.BytesIO()
        with gzip.GzipFile(fileobj=buf, mode='wb', compresslevel=9, mtime=0) as f:
            f.write(raw)
        return buf.getvalue()


def sha12(raw):
    return hashlib.sha256(raw).hexdigest()[:12]


def default_outputs(out_dir=None):
    """مسارا الإخراج: (index.html ، app_page.h)"""
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
        return os.path.join(out_dir, 'index.html'), os.path.join(out_dir, 'app_page.h')
    return os.path.join(APP, 'index.html'), os.path.join(os.path.dirname(APP), 'NASSAR_CAR_ESP32', 'app_page.h')


def header_sha(p_h):
    """البصمة المسجّلة في app_page.h الموجود (أو None إن لم يوجد)"""
    try:
        with open(p_h, encoding='utf-8', errors='replace') as f:
            head = f.read(600)
    except OSError:
        return None
    m = re.search(r'البصمة ([0-9a-f]{12})', head)
    return m.group(1) if m else None


def write_outputs(raw, gz, p_html, p_h):
    with open(p_html, 'wb') as f:
        f.write(raw)
    with open(p_h, 'w', encoding='utf-8', newline='\n') as f:
        f.write('// app_page.h — يُولَّد آليًا بواسطة app/tools/build_app.py من app/index.html. لا تعدّله يدويًا.\n')
        f.write('// المصدر: %d بايت ، بعد الضغط gzip: %d بايت ، البصمة %s\n' % (len(raw), len(gz), sha12(raw)))
        f.write('#ifndef NASSAR_APP_PAGE_H\n#define NASSAR_APP_PAGE_H\n\n#include <stdint.h>\n\n')
        f.write(c_array(gz, 'app_page_html_gz') + '\n\n')
        f.write('const unsigned int app_page_html_gz_len = %d;\n\n#endif\n' % len(gz))


def main():
    check_i18n.safe_console()
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', help='مجلد الإخراج (الافتراضي: ../index.html و ../../NASSAR_CAR_ESP32/app_page.h)')
    a = ap.parse_args()
    page = build()
    raw = page.encode('utf-8')
    gz = gzip_bytes(raw)
    p_html, p_h = default_outputs(a.out)
    write_outputs(raw, gz, p_html, p_h)
    print('index.html  %7d bytes  -> %s' % (len(raw), p_html))
    print('app_page.h  gzip %5d bytes (%.0f%%)  sha %s -> %s' % (len(gz), 100.0 * len(gz) / len(raw), sha12(raw), p_h))


if __name__ == '__main__':
    main()
