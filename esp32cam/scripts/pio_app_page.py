# -*- coding: utf-8 -*-
"""
pio_app_page.py — يعمل تلقائيًا قبل كل بناء لمشروع ESP32 في PlatformIO (extra_scripts = pre:scripts/pio_app_page.py)

يجمع صفحة التحكم من app/src ويقارن بصمتها بالبصمة المكتوبة في NASSAR_CAR_ESP32/app_page.h:
  • لم يتغيّر شيء       ← لا يلمس أي ملف (تبقى الصفحة المختبَرة كما هي)
  • عدّلتَ الصفحة       ← يعيد توليد app_page.h و app/index.html ثم يكمل البناء
  • خطأ في القاموس      ← يوقف البناء برسالة توضّح المشكلة (مفتاح ناقص في إحدى اللغتين…)
لا يحتاج أي برنامج إضافي: يعمل ببايثون الذي يأتي مع PlatformIO.
"""
import os
import sys

Import("env")  # noqa: F821 — يوفّره PlatformIO (SCons)

for _stream in (sys.stdout, sys.stderr):  # طرفية ويندوز قد لا تعرض العربية: لا نتوقف بسبب ذلك
    try:
        _stream.reconfigure(errors="replace")
    except (AttributeError, ValueError):
        pass


def _app_page():
    project = env.subst("$PROJECT_DIR")  # noqa: F821
    tools = os.path.join(project, "app", "tools")
    if not os.path.isfile(os.path.join(tools, "build_app.py")):
        print("NASSAR app page: app/ sources not found -> using NASSAR_CAR_ESP32/app_page.h as is")
        return
    if tools not in sys.path:
        sys.path.insert(0, tools)
    import build_app  # noqa: E402

    p_html, p_h = build_app.default_outputs()
    report = os.path.join(project, "app", "build_errors.txt")
    try:
        page = build_app.build()
    except SystemExit as exc:  # فحص الترجمة فشل
        print("NASSAR app page: ERROR -> %s" % exc)
        try:  # نسخة UTF-8 من الأخطاء في ملف ، تُقرأ بالعربية حتى لو لم تعرضها الطرفية
            errors = build_app.check_i18n.run()[0]
            with open(report, "w", encoding="utf-8") as f:
                f.write("\n".join(["فشل بناء صفحة التحكم:", ""] + errors + ["", str(exc)]) + "\n")
            print("Details (in Arabic, UTF-8): %s" % report)
        except Exception:  # pylint: disable=broad-except
            pass
        print("Fix the problem above in app/src, then build again.")
        env.Exit(1)  # noqa: F821
        return
    except Exception as exc:  # pylint: disable=broad-except
        print("NASSAR app page: ERROR while building the page -> %r" % (exc,))
        env.Exit(1)  # noqa: F821
        return

    if os.path.isfile(report):  # تقرير خطأ قديم لم يعد صحيحًا
        os.remove(report)
    raw = page.encode("utf-8")
    sha = build_app.sha12(raw)
    if build_app.header_sha(p_h) == sha:
        print("NASSAR app page: up to date (sha %s)" % sha)
        return
    gz = build_app.gzip_bytes(raw)
    build_app.write_outputs(raw, gz, p_html, p_h)
    print("NASSAR app page: app_page.h regenerated (%d bytes gzip, sha %s)" % (len(gz), sha))


_app_page()
