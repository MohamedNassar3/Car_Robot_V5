/*
 * Sonar — حساس المسافة HC-SR04 بدون انتظار (مقاطعة PCINT على D12)
 * الحلقة الرئيسية لا تتوقف أبدًا بسبب هذا الحساس.
 */
#ifndef SONAR_H
#define SONAR_H

#include <Arduino.h>
#include "Config.h"

class Sonar {
public:
  void begin();
  void update(uint32_t now);

  // اطلب قياسًا فوريًا (يُحترم الحد الأدنى بين القياسات)
  void requestNow(uint32_t now);

  // المسافة بعد المرشّح (فوري للحركة العادية ، والقفزة تحتاج قياسًا يؤكدها). SONAR_FAR_CM = لا شيء أمامنا.
  uint16_t cm() const    { return cm_; }
  uint16_t rawCm() const { return raw_; }

  // هل لدينا قراءة حديثة (أقل من maxAgeMs)؟
  bool valid(uint32_t now, uint16_t maxAgeMs) const {
    return valid_ && (uint32_t)(now - lastMs_) <= maxAgeMs;
  }

  // هل الحساس يستجيب أصلًا؟ (false = غير موصول أو معطّل)
  bool ok() const { return ok_; }

  // يمسح التاريخ: بعد استدعائه لا تُحسب إلا القياسات التي تبدأ بعده
  void invalidate();

  // عدد القياسات الجديدة منذ آخر invalidate (يتشبّع عند 255)
  uint8_t fresh() const { return fresh_; }

  // عدّاد يزيد مع كل قياس مقبول (يلتف) ، ولحظة إطلاق ذلك القياس — لحساب السرعة من تغيّر المسافة
  uint8_t  seq() const      { return seq_; }
  uint32_t sampleMs() const { return smpMs_; }

private:
  void trigger_();
  void onSample_(uint16_t cm, uint32_t now);
  static uint16_t usToCm_(uint32_t us);

  uint16_t cm_ = SONAR_FAR_CM;
  uint16_t raw_ = SONAR_FAR_CM;
  uint16_t pend_ = SONAR_FAR_CM;      // قفزة تنتظر التأكيد
  uint8_t  rej_ = 0;                  // عدد القفزات المؤجلة المتتالية
  bool     have_ = false;             // لدينا قراءة مقبولة منذ آخر invalidate
  uint8_t  fresh_ = 0;
  uint8_t  seq_ = 0;
  uint32_t smpMs_ = 0;
  bool     valid_ = false;
  bool     ok_ = true;
  uint8_t  miss_ = 0;
  uint32_t trigMs_ = 0;
  uint32_t invalidAtMs_ = 0;
  uint32_t lastMs_ = 0;
};

extern Sonar sonar;

#endif
