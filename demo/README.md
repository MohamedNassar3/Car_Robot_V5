# العرض التجريبي (Hugging Face)

> **In English:** a static web page that lets anyone try the robot without the robot: the real control page on a phone (drives) and on a
> laptop (watches), both talking to one simulated car in a simulated room. `python demo/build.py`, then open `demo/space/` through any web server.

صفحة واحدة تعمل في أي متصفح بلا روبوت: **شاشة الجوال** تقود ، و**شاشة الحاسوب** تشاهد ، و**مخطط الغرفة** يُسحب فيه الروبوت والأشخاص.
الشاشتان هما `esp32cam/app/index.html` الحقيقية نفسها ، والذي يردّ عليهما روبوت افتراضي بدل لوحة الكاميرا.

| الملف | ما فيه |
|---|---|
| `src/world.js` | الروبوت الافتراضي: الحركة ، والأوضاع الستة ، والسونار ، وخريطة الغرفة ، وصورة الكاميرا ، وردود `/api/*` |
| `src/shim.js` | يوصل طلبات الصفحة بالروبوت الافتراضي (يوضع داخل نسخة الصفحة) |
| `src/index.html` | الغلاف: الشاشتان والغرفة وأزرار «جرّب» ، بالإنجليزية والعربية |
| `src/SPACE_README.md` | وصف المساحة على Hugging Face |
| `build.py` | يجمعها في `demo/space/` (أربعة ملفات ، هي كل ما يُرفع) |
| `test.js` | يختبر الناتج في متصفح حقيقي بلا واجهة |

```
python demo/build.py https://github.com/USER/REPO     (الرابط اختياري: يظهر زر Source code)
node demo/test.js                                     (اللقطات في demo/out/)
```

- أعد البناء بعد كل تعديل في صفحة الروبوت.
- **لا صور حقيقية فيه:** الأشخاص (سارة وعمر والزائر) رسوم وأسماء مخترعة ، وكل ما يرفعه الزائر يبقى في متصفحه.
- **ذكاء الوجوه لا يعمل هنا:** المحاكي يعرف مسبقًا مكان كل شخص واسمه. على الروبوت الحقيقي يقوم بذلك ESP32-S3.
