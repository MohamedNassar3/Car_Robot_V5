/*
 * Chassis — طبقة القيادة بين الأوضاع والمحركات:
 *   • خلط (سرعة أمامية + انعطاف) إلى عجلتين ، مع تخفيف السرعة في المنعطفات الحادة
 *   • تثبيت الاتجاه بالجيرو عند السير المستقيم
 *   • اللفّ بزاوية دقيقة بالجيرو (turnBy) بمنحنى تباطؤ دوراني واستباق للهدف
 *   • حارس التصادم الديناميكي: مسافته تتغير لحظيًا مع سرعة السيارة الفعلية
 *
 * الاتفاقية: steer موجب = انعطاف يمينًا ، الزاوية الموجبة = يمين.
 * كل الدوال آمنة للاستدعاء المتكرر في كل دورة.
 */
#ifndef CHASSIS_H
#define CHASSIS_H

#include <Arduino.h>
#include "Config.h"

class Chassis {
public:
  void begin();

  void drive(int16_t thr, int16_t steer);     // -255..255 ؛ تثبيت اتجاه عند steer≈0
  void wheels(int16_t left, int16_t right);   // عجلتان مباشرتان (بلا تثبيت اتجاه)
  void stop();                                // إيقاف بتباطؤ (زمن التوقف)
  void halt();                                // إيقاف فوري + إلغاء أي لفّ

  // لفّ بزاوية بالجيرو. يعيد false إن كان هناك لفّ جارٍ.
  // cb(code) عند الانتهاء: 1 تم ، 2 أُلغي ، 3 انتهت المهلة
  bool turnBy(int16_t deg, uint8_t speed, uint16_t timeoutMs, void (*cb)(uint8_t) = 0);
  void cancelTurn();
  bool turning() const { return turning_; }

  bool guardBlocking() const { return guardBlock_; }
  // حدّا الحارس الآن (سم) حسب السرعة الفعلية: خط «الخطر» (كبح فوري) وبداية «التباطؤ». يُرسلان للتطبيق.
  uint16_t guardStopNow() const { return gStop_; }
  uint16_t guardSlowNow() const { return gSlow_; }
  // يوقف الحارس مؤقتًا: قياس السرعة القصوى له قاعدة توقف خاصة به ، وتباطؤ الحارس المريح يفسد القياس
  bool     guardOff = false;

  void update(uint32_t now);                  // بعد الأوضاع وقبل المحركات

private:
  void apply_(int16_t l, int16_t r);
  bool guardActive_(uint32_t now) const;
  void guardLimits_();
  uint16_t comfortDecel_() const;
  void finishTurn_(uint8_t code);

  // تثبيت الاتجاه
  bool     straightPrev_ = false;
  bool     holdValid_ = false;
  float    holdYaw_ = 0;
  uint32_t straightSince_ = 0;

  // اللفّ
  bool     turning_ = false;
  void   (*turnCb_)(uint8_t) = 0;
  uint32_t turnStart_ = 0;
  uint32_t turnTimeout_ = 0;
  uint32_t turnFallbackMs_ = 0;
  float    turnTarget_ = 0;
  int8_t   turnDir_ = 1;
  uint8_t  turnSpeed_ = TURN_DEFAULT_PWM;
  uint8_t  turnOk_ = 0;
  bool     turnUseGyro_ = true;

  // الحارس
  bool     guardBlock_ = false;
  uint16_t gStop_ = 15, gSlow_ = 40;
};

extern Chassis chassis;

#endif
