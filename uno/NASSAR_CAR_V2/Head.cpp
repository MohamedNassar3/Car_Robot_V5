#include "Head.h"

Head head;

void Head::begin() {
  pan_.pin = PIN_SERVO_PAN;
  pan(90);
}

void Head::move_(Axis &a, int16_t angle, int16_t lo, int16_t hi) {
  if (angle < lo) angle = lo;
  if (angle > hi) angle = hi;
  if (angle == a.cur) return;                                  // نفس الزاوية المطلوبة سابقًا: لا شيء يتغير

  uint32_t now = millis();
  int16_t travel = (a.cur < 0) ? 90 : abs(angle - a.cur);      // مجهول: نفترض أسوأ حالة
  uint32_t ms = (uint32_t)travel * 1000UL / SERVO_DEG_PER_S + SERVO_MARGIN_MS;
  // إن كانت حركة سابقة ما زالت جارية فنُكمل الزمن المتبقي لها ثم الحركة الجديدة (تقدير متحفّظ).
  // هامش الأمان يُضاف مرة واحدة لآخر حركة فقط: السيرفو يكمل دورانه نحو الزاوية الجديدة ولا يتوقف بين الأوامر.
  // (كان الهامش يتراكم مع كل أمر أثناء سحب الرأس، فتتأخر عودة حارس التصادم بعد تركه)
  uint32_t prevEnd = a.readyAt - SERVO_MARGIN_MS;
  uint32_t base = ((int32_t)(prevEnd - now) > 0) ? prevEnd : now;
  if (!a.attached) {
    a.servo.attach(a.pin);
    a.attached = true;
  }
  a.servo.write(angle);
  a.cur = angle;
  a.readyAt = base + ms;
  a.detachAt = a.readyAt + SERVO_HOLD_MS;
}

void Head::pan(int16_t angle)  { move_(pan_, angle, PAN_MIN, PAN_MAX); }

void Head::service_(Axis &a, uint32_t now) {
  if (a.attached && (int32_t)(now - a.detachAt) >= 0) {
    a.servo.detach();
    a.attached = false;
  }
}

void Head::update(uint32_t now) {
  service_(pan_, now);
}
