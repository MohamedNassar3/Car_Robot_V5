#include "Sensors.h"

Sensors sensors;

void Sensors::begin() {
  pinMode(PIN_TRACK_L, INPUT);
  pinMode(PIN_TRACK_M, INPUT);
  pinMode(PIN_TRACK_R, INPUT);
  pinMode(PIN_VBAT, INPUT);
  pinMode(PIN_KEY, INPUT_PULLUP);
  vbat_ = analogRead(PIN_VBAT) * BATT_SCALE;
  tl_ = analogRead(PIN_TRACK_L);
  tm_ = analogRead(PIN_TRACK_M);
  tr_ = analogRead(PIN_TRACK_R);
  lastBattMs_ = lastTrackMs_ = millis();
}

void Sensors::update(uint32_t now) {
  // ── حساسات الخط + كشف الرفع: كل 8 ms ──
  if ((uint32_t)(now - lastTrackMs_) >= 8) {
    lastTrackMs_ = now;
    tl_ = analogRead(PIN_TRACK_L);
    tm_ = analogRead(PIN_TRACK_M);
    tr_ = analogRead(PIN_TRACK_R);

    bool all = (tl_ > LIFT_ADC) && (tm_ > LIFT_ADC) && (tr_ > LIFT_ADC);
    if (all) {
      clearSince_ = 0;
      if (liftSince_ == 0) liftSince_ = now;
      if (now - liftSince_ >= 120) lifted_ = true;       // يجب أن تستمر 120ms حتى لا نتأثر بوميض لحظي
    } else {
      liftSince_ = 0;
      if (lifted_) {
        if (clearSince_ == 0) clearSince_ = now;
        if (now - clearSince_ >= 60) lifted_ = false;
      }
    }
  }

  // ── البطارية: كل 100 ms مع تنعيم ──
  if ((uint32_t)(now - lastBattMs_) >= 100) {
    lastBattMs_ = now;
    float v = analogRead(PIN_VBAT) * BATT_SCALE;
    vbat_ = vbat_ * 0.8f + v * 0.2f;
    if (vbat_ < BATT_LOW_V) {
      if (lowSince_ == 0) lowSince_ = now;
      if (now - lowSince_ > 2000) battLow_ = true;       // منخفض لأكثر من ثانيتين
    } else {
      lowSince_ = 0;
      if (vbat_ > BATT_LOW_V + BATT_LOW_HYST_V) battLow_ = false;
    }
  }

  // ── الزر: إزالة ارتداد + حدث واحد لكل ضغطة ──
  bool pressed = (digitalRead(PIN_KEY) == LOW);
  if (pressed != keyRaw_) { keyRaw_ = pressed; keyChangeMs_ = now; }
  if ((uint32_t)(now - keyChangeMs_) >= 30 && keyRaw_ != keyStable_) {
    keyStable_ = keyRaw_;
    if (keyStable_ && (uint32_t)(now - keyLockMs_) >= 300) {
      keyEvt_ = true;
      keyLockMs_ = now;
    }
  }
}

bool Sensors::keyEvent() {
  bool e = keyEvt_;
  keyEvt_ = false;
  return e;
}
