/*
 * Leds — مؤشر الحالة (LED واحد WS2812) بأنماط بلا انتظار ، بمشغّل مدمج دقيق التوقيت (بلا مكتبة خارجية)
 */
#ifndef LEDS_H
#define LEDS_H

#include <Arduino.h>
#include "Config.h"

class Leds {
public:
  void begin();
  void update(uint32_t now);
  void setBrightness(uint8_t b);

  void setMode(uint8_t mode);                          // اللون الأساسي حسب الوضع (ويمسح اللون اليدوي)
  void setBase(uint8_t mode);                          // نفسه بدون مسح اللون اليدوي
  void setHue(uint8_t hue);                            // لون ثابت بالتدرّج (للرقص)
  void setRgb(uint8_t r, uint8_t g, uint8_t b);        // لون أساسي ثابت (0,0,0 = مطفأ)
  void setManual(uint8_t r, uint8_t g, uint8_t b, uint32_t ttlMs);  // لون من التطبيق (ttl=0: بلا انتهاء)
  void clearManual();
  bool takeManualExpired();                            // true مرة واحدة عند انتهاء مهلة اللون اليدوي
  void flash(uint8_t r, uint8_t g, uint8_t b, uint16_t ms);          // وميض قصير

private:
  enum Pattern : uint8_t { PAT_SOLID, PAT_BREATHE };
  void show_(uint8_t r, uint8_t g, uint8_t b);

  Pattern  pat_ = PAT_BREATHE;
  uint8_t  baseR_ = 148, baseG_ = 0, baseB_ = 211;
  bool     manual_ = false;
  uint8_t  manR_ = 0, manG_ = 0, manB_ = 0;
  uint32_t manUntil_ = 0;
  bool     manHasTtl_ = false;
  bool     manExpired_ = false;
  uint32_t flashUntil_ = 0;
  uint8_t  flashR_ = 0, flashG_ = 0, flashB_ = 0;
  uint32_t lastMs_ = 0;
  uint8_t  lastR_ = 0, lastG_ = 0, lastB_ = 0;
  bool     force_ = true;                              // إجبار العرض التالي (أول عرض أو بعد تغيير السطوع)
  uint8_t  bright_ = 50;                              // السطوع 0..255
};

extern Leds leds;

#endif
