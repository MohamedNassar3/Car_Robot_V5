/*
 * ═══════════════════════════════════════════════════════════════════════
 *  NASSAR_CAR_V2 — برنامج روبوت YAYA_SENO (Arduino UNO)
 * ═══════════════════════════════════════════════════════════════════════
 *  ● حلقة تعاونية بلا أي delay: الروبوت يستجيب للأوامر في كل لحظة مهما كان وضعه.
 *  ● يتواصل مع برنامج NASSAR_CAR_ESP32 على لوحة الكاميرا (Serial 57600 ، إطارات {...}) بلغة أوامر NASSAR فقط
 *    (توافق التطبيق القديم للكيت أُزيل في الإصدار 2.2).
 *  ● أوضاع: يدوي ، تتبّع خط ، تجنّب عوائق ، متابعة ، رقص ؛ ومهام: لفّ بزاوية ، مسح راداري ، قياس السرعة القصوى.
 *  ● أمان: مهلة أمان لأوامر القيادة، حارس تصادم ديناميكي (مسافته حسب السرعة الفعلية)، تثبيت اتجاه بالجيرو،
 *    مؤقت حراسة. وتسارع محسوب للإقلاع والتوقف والالتفاف (Motors).
 *  ● الإعدادات تُحفظ في EEPROM وتبقى بعد الإطفاء (Params.cpp).
 *
 *  هيكل الملفات (كل ملف مسؤول عن شيء واحد):
 *    Config.h     كل الإعدادات والدبابيس      Robot.h / Params.cpp   الأوضاع والمعاملات وحفظها
 *    Motors       المحركات + تسارع تدريجي     Sonar     السونار بالمقاطعة
 *    Gyro         الجيروسكوب والاتجاه         Sensors   خط/بطارية/رفع/زر
 *    Head         سيرفو الرأس                 Leds      مؤشر الحالة
 *    Controls     زر اللوحة                   Chassis   قيادة + لفّ + حارس ديناميكي
 *    Modes        الأوضاع والمهام             Protocol  لغة الأوامر
 *
 *  ملاحظة هامة عند الإقلاع: ضع الروبوت ثابتًا على الأرض ~ثانية واحدة (معايرة الجيرو).
 */

#include <Arduino.h>
#include <avr/wdt.h>

#include "Config.h"
#include "Robot.h"
#include "Motors.h"
#include "Sonar.h"
#include "Gyro.h"
#include "Sensors.h"
#include "Head.h"
#include "Leds.h"
#include "Chassis.h"
#include "Modes.h"
#include "Controls.h"
#include "Protocol.h"

extern uint8_t g_resetFlags;             // Safety.cpp

void setup() {
  // 1) أمان أولًا: المحركات مطفأة قبل أي شيء آخر
  motors.begin();

  // 2) المعاملات (القيم الافتراضية ثم آخر إعدادات محفوظة في EEPROM) والأجهزة
  paramsDefaults();
  paramsLoad();
  leds.begin();
  sensors.begin();
  sonar.begin();
  head.begin();
  bool gyroOk = gyro.begin();            // يعاير الجيرو (~0.7 ث) والروبوت ساكن
  chassis.begin();
  controls.begin();                      // زر اللوحة
  paramsApply();
  modes.begin();
  protocol.begin();                      // Serial مع ESP32

  // 3) إشارة جاهزية: أخضر = كل شيء سليم ، برتقالي = الجيرو لا يعمل
  if (gyroOk) leds.flash(0, 255, 0, 400);
  else        leds.flash(255, 120, 0, 900);
  protocol.bootFrame(g_resetFlags);      // التطبيق المتصل يعرف أن الأردوينو أعاد التشغيل (وسببه إن عُرف)

#if USE_WATCHDOG
  wdt_enable(WDTO_2S);
#endif
}

void loop() {
#if USE_WATCHDOG
  wdt_reset();
#endif
  uint32_t now = millis();

  // الجيرو أولًا لأنه الأكثر حساسية للتوقيت (قراءة كل 4 ms)
  bool still = motors.idle() && (uint32_t)(now - motors.lastActiveMs()) > 300;
  gyro.update(micros(), still);

  sensors.update(now);
  sonar.update(now);
  controls.update(now);       // زر اللوحة
  modes.update(now);          // الوضع الحالي والمهام → يحدّد الهدف عبر chassis
  chassis.update(now);        // متحكّم اللفّ
  motors.update(now);         // التسارع التدريجي وكتابة العتاد
  head.update(now);
  leds.update(now);
  protocol.update(now);       // أوامر واردة + حالة دورية + تفريغ الإرسال
  paramsService(now);         // حفظ الإعدادات المتغيّرة في EEPROM (بلا انتظار)
}
