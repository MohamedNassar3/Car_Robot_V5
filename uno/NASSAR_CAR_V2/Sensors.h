/*
 * Sensors — حساسات الخط الثلاثة، كشف الرفع عن الأرض، جهد البطارية، وزر اللوحة
 */
#ifndef SENSORS_H
#define SENSORS_H

#include <Arduino.h>
#include "Config.h"

class Sensors {
public:
  void begin();
  void update(uint32_t now);

  uint16_t trackL() const { return tl_; }
  uint16_t trackM() const { return tm_; }
  uint16_t trackR() const { return tr_; }
  bool lineL() const { return inLine_(tl_); }
  bool lineM() const { return inLine_(tm_); }
  bool lineR() const { return inLine_(tr_); }
  void setLineS(uint16_t s) { lineS_ = s; }

  bool  lifted() const  { return lifted_; }    // السيارة مرفوعة عن الأرض؟
  float battV() const   { return vbat_; }
  bool  battLow() const { return battLow_; }

  bool keyEvent();                             // true مرة واحدة لكل ضغطة على الزر

private:
  bool inLine_(uint16_t v) const { return v >= lineS_ && v <= LINE_WINDOW_E; }

  uint16_t tl_ = 0, tm_ = 0, tr_ = 0;
  uint16_t lineS_ = 250;
  bool     lifted_ = false;
  uint32_t liftSince_ = 0, clearSince_ = 0;

  float    vbat_ = 0;
  bool     battLow_ = false;
  uint32_t lowSince_ = 0;
  uint32_t lastBattMs_ = 0, lastTrackMs_ = 0;

  bool     keyRaw_ = false, keyStable_ = false, keyEvt_ = false;
  uint32_t keyChangeMs_ = 0, keyLockMs_ = 0;
};

extern Sensors sensors;

#endif
