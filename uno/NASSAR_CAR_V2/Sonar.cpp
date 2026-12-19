#include "Sonar.h"

Sonar sonar;

#if SONAR_USE_PCINT
#if PIN_SONAR_ECHO != 12
#error "وضع PCINT مكتوب للدبوس D12 (PB4). غيّر SONAR_USE_PCINT إلى 0 أو عدّل المقاطعة."
#endif

// حالة القياس: 0 خامل ، 1 ننتظر ارتفاع الصدى ، 2 ننتظر نزوله ، 3 اكتمل
static volatile uint8_t  g_state = 0;
static volatile uint32_t g_rise = 0;
static volatile uint32_t g_fall = 0;

ISR(PCINT0_vect) {
  uint32_t t = micros();
  if (PINB & _BV(PB4)) {                 // D12 ارتفع: بدأ الصدى
    if (g_state == 1) { g_rise = t; g_state = 2; }
  } else {                               // D12 نزل: انتهى الصدى
    if (g_state == 2) { g_fall = t; g_state = 3; }
  }
}
#endif

uint16_t Sonar::usToCm_(uint32_t us) {
  uint32_t cm = us / 58UL;
  if (cm < 2) cm = 2;                    // أدنى مدى للحساس
  if (cm > SONAR_FAR_CM) cm = SONAR_FAR_CM;
  return (uint16_t)cm;
}

void Sonar::begin() {
  pinMode(PIN_SONAR_TRIG, OUTPUT);
  digitalWrite(PIN_SONAR_TRIG, LOW);
  pinMode(PIN_SONAR_ECHO, INPUT);
#if SONAR_USE_PCINT
  PCICR  |= _BV(PCIE0);                  // تفعيل مجموعة D8..D13
  PCMSK0 |= _BV(PCINT4);                 // D12 فقط
#endif
  trigMs_ = millis();
  invalidAtMs_ = trigMs_;
}

void Sonar::invalidate() {
  valid_ = false;
  have_ = false;
  rej_ = 0;
  fresh_ = 0;
  invalidAtMs_ = millis();
}

static inline uint16_t absDiff(uint16_t a, uint16_t b) { return a > b ? a - b : b - a; }

// مرشّح سريع: القياس القريب من القراءة الحالية (حركة عادية) يُقبل فورًا بلا أي تأخير.
// القفزة المفاجئة (جسم ظهر أو اختفى ، أو ضجيج) تنتظر قياسًا واحدًا يؤكدها: إن أكدها فهي تغيّر حقيقي ،
// وإن لم يؤكدها فهي ضجيج يُهمل. وإن استمرت الفوضى ثلاثة قياسات نأخذ الأقرب (الأحذر).
// (الوسيط القديم لآخر 3 قياسات كان يؤخر كل تغيّر قياسين كاملين.)
void Sonar::onSample_(uint16_t cm, uint32_t now) {
  ok_ = true;
  miss_ = 0;
  if (trigMs_ < invalidAtMs_) return;    // قياس بدأ قبل invalidate → قديم
  raw_ = cm;
  if (have_ && absDiff(cm, cm_) > SONAR_JUMP_CM) {
    if (!(rej_ && absDiff(cm, pend_) <= SONAR_JUMP_CM)) {   // لم يؤكدها القياس السابق
      if (rej_ < 2) { rej_++; pend_ = cm; return; }
      if (pend_ < cm) cm = pend_;
    }
  }
  rej_ = 0;
  have_ = true;
  cm_ = cm;
  valid_ = true;
  lastMs_ = now;
  smpMs_ = trigMs_;
  seq_++;
  if (fresh_ < 255) fresh_++;
}

void Sonar::trigger_() {
#if SONAR_USE_PCINT
  noInterrupts();
  g_state = 1;
  interrupts();
#endif
  digitalWrite(PIN_SONAR_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_SONAR_TRIG, LOW);
  trigMs_ = millis();
}

void Sonar::requestNow(uint32_t now) {
#if SONAR_USE_PCINT
  uint8_t st;
  noInterrupts(); st = g_state; interrupts();
  if (st != 0) return;                   // قياس جارٍ
#endif
  if ((uint32_t)(now - trigMs_) < SONAR_MIN_GAP_MS) return;
  trigger_();
}

void Sonar::update(uint32_t now) {
#if SONAR_USE_PCINT
  uint8_t st;
  uint32_t rise, fall;
  noInterrupts(); st = g_state; rise = g_rise; fall = g_fall; interrupts();

  if (st == 3) {                         // اكتمل قياس
    noInterrupts(); g_state = 0; interrupts();
    onSample_(usToCm_(fall - rise), now);
  } else if (st == 1) {                  // لم يبدأ الصدى
    if ((uint32_t)(now - trigMs_) > SONAR_NOECHO_MS) {
      noInterrupts(); if (g_state == 1) g_state = 0; interrupts();
      if (miss_ < 255) miss_++;
      if (miss_ >= 8) ok_ = false;       // 8 مرات متتالية بلا صدى: الحساس غير موصول
    }
  } else if (st == 2) {                  // بدأ الصدى ولم ينتهِ: لا شيء أمامنا
    if ((uint32_t)(now - trigMs_) > SONAR_PULSE_TIMEOUT_MS) {
      noInterrupts(); if (g_state == 2) g_state = 0; interrupts();
      onSample_(SONAR_FAR_CM, now);
    }
  }

  noInterrupts(); st = g_state; interrupts();
  if (st == 0 && (uint32_t)(now - trigMs_) >= SONAR_PERIOD_MS) trigger_();

#else   // ── وضع احتياطي: pulseIn مع مهلة (يحجب الحلقة حتى 25 ms) ──
  if ((uint32_t)(now - trigMs_) < SONAR_PERIOD_MS) return;
  digitalWrite(PIN_SONAR_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_SONAR_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_SONAR_TRIG, LOW);
  trigMs_ = millis();
  unsigned long us = pulseIn(PIN_SONAR_ECHO, HIGH, 25000UL);
  if (us == 0) {                         // انتهت المهلة
    if (miss_ < 255) miss_++;
    if (miss_ >= 8) ok_ = false;
    onSample_(SONAR_FAR_CM, now);
  } else {
    onSample_(usToCm_(us), now);
  }
#endif
}
