# lib/ — ذكاء الوجوه: مكتبة ESP-DL ومكوّنا الوجوه من Espressif

ثلاث مكتبات تستعملها PlatformIO في البيئة `esp32s3cam` فقط (حين يكون `custom_face_ai = yes`)، كلها من Espressif برخصة MIT ومنقولة بلا تعديل:

| المجلد | الإصدار | ما فيه |
|---|---|---|
| `esp-dl/` | 3.3.17 | مكتبة الذكاء نفسها ([espressif/esp-dl](https://github.com/espressif/esp-dl)) من مصدرها ، مبنية بكل العمليات |
| `human_face_detect/` | 0.5.3 | كشف الوجوه ونقاطها الخمس ، والنموذجان `human_face_detect_msr_s8_v1` + `human_face_detect_mnp_s8_v1` |
| `human_face_recognition/` | 0.3.4 | بصمة الوجه للتعرّف ، والنموذج `human_face_feat_mfn_s8_v1` |

## لماذا نبني ESP-DL من مصدرها؟

نواة Arduino-ESP32 4.0.0 تأتي بنسخة مختصرة من ESP-DL بُنيت لميزات الصوت: فيها 11 عملية فقط ، بلا `Concat` ولا `PRelu` ولا نوى الالتفاف
8-بت التي تحتاجها نماذج الوجوه. معها كان تحميل النموذج يفشل («Do not support Concat») ثم تُعيد اللوحة تشغيلها.
لذلك:

- `esp-dl/` هو مصدر الحزمة الرسمية من [سجل مكوّنات Espressif](https://components.espressif.com/components/espressif/esp-dl) كما هو
  (فُحصت ملفاته الـ421 مقابل `CHECKSUMS.json` الرسمي) ، بأجزاء ESP32-S3 فقط (بلا نوى الشرائح الأخرى ، وبلا مجلد الصوت ، وبلا المكتبات
  الثنائية لقارئ النماذج: النواة تأتي بـ `libfbs_model.a` نفسها).
- `esp-dl/gen/` جداول ولّدها سكربت Espressif الرسمي `spec/generate.py` في وضع «كل العمليات» (بلا `--strip`) للشريحة esp32s3 (الأمر في آخر هذا الملف):
  الـ80 عملية كلها مسجّلة ، وكل نوى الالتفاف وعمليات العناصر.
- `esp-dl/library.json` (من عندي) يترجم المجلدات نفسها التي يترجمها `CMakeLists.txt` الرسمي للشريحة (16 مجلدًا) ، بخياراته نفسها (`-O3 -ffast-math`).
- `esp-dl/own_headers.py` (من عندي): رؤوس ESP-DL في النواة أقدم من هذا الإصدار ، وPlatformIO يضع مجلداتها قبل مجلدات المكتبة حين يترجم
  المكتبة نفسها ، فهذا السكربت يحذفها من ترجمة المكتبة وحدها. أما مكتبتا الوجوه و`face_glue.cpp` فتريان رؤوس المكتبة أولًا.
- `scripts/pio_face_link.py` يُخرج النسخة المختصرة من الربط فلا تتعارض النسختان.

الأثر: البرنامج كله 4,300,788 بايت من 6,684,672 متاحة (64.3%) ، أصغر بنحو 400KB مما كان مع 3.3.13. والذاكرة 25.6%.
النموذجان يعملان على نواة واحدة كما كانا (`Model::run()` يعمل افتراضيًا على نواة واحدة ، ولا تُنشأ مهمة النواة الثانية).

## الحزم والتضمين

عند Build يحزم `scripts/pio_face_models.py` ملفات النماذج (`.espdl`) بصيغة PDL3 التي يقرؤها ESP-DL ، ثم يضمّها `face_glue.cpp`
إلى البرنامج في الفلاش. كل الحساب على لوحة الكاميرا ، بلا إنترنت.

## إعادة توليد جداول `gen/` (عند ترقية ESP-DL فقط)

بعد تنزيل الحزمة الجديدة وفكّها في مجلد `<pkg>` (يحتاج Python مع `pyyaml` ، وهو في Python الخاص بـ PlatformIO):
```
python -I <pkg>/spec/generate.py --target esp32s3 --out-dir gen
```
ثم انسخ `gen/dl_module_register.inc` و`gen/select/` إلى `esp-dl/gen/` ، وطابِق `srcFilter` في `esp-dl/library.json` مع `SRC_DIRS`
في `CMakeLists.txt` الرسمي للشريحة esp32s3.

## License / الرخصة

ESP-DL and both face components are © Espressif Systems (Shanghai) Co., Ltd., released under the **MIT License**; each folder keeps its
original `LICENSE` file. They are redistributed here unmodified, apart from the added `library.json` build descriptors, the small
`esp-dl/own_headers.py` build script and the generated `esp-dl/gen/` tables (produced by Espressif's own `spec/generate.py`).
