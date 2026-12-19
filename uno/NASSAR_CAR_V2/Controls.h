/*
 * Controls — التحكم المحلي: زر اللوحة
 *   كل ضغطة تنقل الروبوت إلى الوضع التالي: خط ← تجنّب ← متابعة ← رقص ← خمول
 * (أُزيل ريموت الأشعة تحت الحمراء في الإصدار 2.1 ؛ التحكم الكامل من التطبيق)
 */
#ifndef CONTROLS_H
#define CONTROLS_H

#include <Arduino.h>
#include "Config.h"

class Controls {
public:
  void begin() {}
  void update(uint32_t now);

private:
  void keyCycle_();
};

extern Controls controls;

#endif
