/*
 * Head — سيرفو الرأس (يحمل السونار والكاميرا) ، بحركة بلا انتظار. (سيرفو الإمالة الاختياري أُزيل في الإصدار 2.3)
 * الزاوية 90 = أمام. الزاوية الأصغر = اليمين، الأكبر = اليسار (كما في الكود الأصلي).
 * يُفصل السيرفو تلقائيًا بعد الاستقرار لمنع الاهتزاز وتوفير الطاقة.
 */
#ifndef HEAD_H
#define HEAD_H

#include <Arduino.h>
#include <Servo.h>
#include "Config.h"

class Head {
public:
  void begin();
  void update(uint32_t now);

  void pan(int16_t angle);

  int16_t panAngle()  const { return pan_.cur; }

  bool     panSettled(uint32_t now) const { return (int32_t)(now - pan_.readyAt) >= 0; }
  uint32_t panReadyAt() const { return pan_.readyAt; }
  bool     panCentered() const { return abs(pan_.cur - 90) <= GUARD_PAN_TOL; }

private:
  struct Axis {
    Servo    servo;
    uint8_t  pin = 0;
    int16_t  cur = -1;          // آخر زاوية أُمرنا بها (-1 = مجهولة)
    bool     attached = false;
    uint32_t readyAt = 0;       // متى نتوقع أن يصل
    uint32_t detachAt = 0;
  };

  void move_(Axis &a, int16_t angle, int16_t lo, int16_t hi);
  void service_(Axis &a, uint32_t now);

  Axis pan_;
};

extern Head head;

#endif
