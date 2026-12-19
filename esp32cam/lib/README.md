# lib/ — ذكاء الوجوه: مكتبة ESP-DL ومكوّنا الوجوه من Espressif

ثلاث مكتبات تستعملها PlatformIO في البيئة `esp32s3cam` فقط (حين يكون `custom_face_ai = yes`)، كلها من Espressif برخصة MIT ومنقولة بلا تعديل:

| المجلد | الإصدار | ما فيه |
|---|---|---|
| `esp-dl/` | 3.3.13 | مكتبة الذكاء نفسها ([espressif/esp-dl](https://github.com/espressif/esp-dl)) من مصدرها ، مبنية بكل العمليات |
| `human_face_detect/` | 0.5.1 | كشف الوجوه ونقاطها الخمس ، والنموذجان `human_face_detect_msr_s8_v1` + `human_face_detect_mnp_s8_v1` |
| `human_face_recognition/` | 0.3.3 | بصمة الوجه للتعرّف ، والنموذج `human_face_feat_mfn_s8_v1` |

## لماذا نبني ESP-DL من مصدرها؟

نواة Arduino-ESP32 4.0.0 تأتي بنسخة مختصرة من ESP-DL بُنيت لميزات الصوت: فيها 11 عملية فقط ، بلا `Concat` ولا `PRelu` ولا نوى الالتفاف
8-بت التي تحتاجها نماذج الوجوه. معها كان تحميل النموذج يفشل («Do not support Concat») ثم تُعيد اللوحة تشغيلها.
لذلك:

- `esp-dl/` هو مصدر الحزمة الرسمية من [سجل مكوّنات Espressif](https://components.espressif.com/components/espressif/esp-dl) كما هو
  (فُحصت ملفاته الـ489 مقابل `CHECKSUMS.json` الرسمي) ، بأجزاء ESP32-S3 فقط (بلا نوى الشرائح الأخرى ، وبلا المكتبات الثنائية لقارئ النماذج:
  النواة تأتي بـ `libfbs_model.a` نفسها).
- `esp-dl/gen/` جداول ولّدها سكربت Espressif الرسمي `cmake/compile_finalize.py` في وضع «كل العمليات» للشريحة esp32s3 (الأمر في آخر هذا الملف).
- `esp-dl/library.json` (من عندي) يترجم المصادر نفسها التي يترجمها `CMakeLists.txt` الرسمي للشريحة ، بخياراته نفسها (`-O3 -ffast-math`).
- `scripts/pio_face_link.py` يُخرج النسخة المختصرة من الربط فلا تتعارض النسختان.
- رؤوس ESP-DL في النواة مطابقة بايتًا ببايت لرؤوس هذا المصدر (204 ملفات) ، فبقية البرنامج يترجم كما هو.

الأثر: نحو 720KB إضافية في البرنامج (4.7MB من 6.4MB متاحة).

## الحزم والتضمين

عند Build يحزم `scripts/pio_face_models.py` ملفات النماذج (`.espdl`) بصيغة PDL3 التي يقرؤها ESP-DL ، ثم يضمّها `face_glue.cpp`
إلى البرنامج في الفلاش. كل الحساب على لوحة الكاميرا ، بلا إنترنت.

## إعادة توليد جداول `gen/` (عند ترقية ESP-DL فقط)

بعد تنزيل الحزمة الجديدة وفكّها في مجلد `<pkg>`:
```
python -I <pkg>/cmake/compile_finalize.py --ops <pkg>/spec/ops.yml --kernels <pkg>/spec/kernels.yml --conv-yml <pkg>/spec/select/Conv.yml
  --target esp32s3 --component-dir <pkg> --header gen/dl_compile_config.h --srcs gen/dl_compile_srcs.cmake --kernel-inc gen/dl_kernel.inc
  --conv-select gen/dl_conv_select.inc --module-includes-inc gen/dl_module_includes.inc --module-register-inc gen/dl_module_register.inc
```
ثم حدّث قائمة المصادر في `esp-dl/library.json` من `gen/dl_compile_srcs.cmake`.

## License / الرخصة

ESP-DL and both face components are © Espressif Systems (Shanghai) Co., Ltd., released under the **MIT License**; each folder keeps its
original `LICENSE` file. They are redistributed here unmodified, apart from the added `library.json` build descriptors and the generated
`esp-dl/gen/` tables (produced by Espressif's own `compile_finalize.py`).
