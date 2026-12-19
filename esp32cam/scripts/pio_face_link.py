# -*- coding: utf-8 -*-
"""
pio_face_link.py — يعمل بعد إعداد البناء (extra_scripts: post) ، وفقط في بيئة فيها  custom_face_ai = yes

نواة Arduino-ESP32 4.0.0 تأتي بنسخة مختصرة من مكتبة ESP-DL (libespressif__esp-dl.a) بُنيت لميزات الصوت:
فيها 11 عملية فقط ، بلا Concat ولا PRelu ولا نوى الالتفاف 8-بت التي تحتاجها نماذج الوجوه ، فيفشل تحميلها.
لذلك نبني ESP-DL 3.3.13 كاملة من مصدرها (lib/esp-dl) ، وهنا نُخرج النسخة المختصرة من الربط كي لا تتعارض معها.
"""
Import("env")  # noqa: F821 — يوفّره PlatformIO (SCons)

DROP = "-lespressif__esp-dl"

if env.GetProjectOption("custom_face_ai", "no").strip().lower() in ("yes", "1", "true"):  # noqa: F821
    libs = list(env.get("LIBS", []))  # noqa: F821
    kept = [lib for lib in libs if str(lib) != DROP]
    if len(kept) != len(libs):
        env.Replace(LIBS=kept)  # noqa: F821
        print("NASSAR face AI: ESP-DL from lib/esp-dl (the core's reduced copy is not linked)")
    else:
        print("NASSAR face AI: WARNING -> %s not found in LIBS; the core's ESP-DL may still be linked" % DROP)
