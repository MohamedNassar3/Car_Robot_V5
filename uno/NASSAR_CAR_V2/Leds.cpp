#include "Leds.h"
#include "Robot.h"
#include "Sensors.h"

Leds leds;

// ───────────────────────── مشغّل WS2812 (بلا مكتبة FastLED: يوفّر ~1.7 كيلوبايت لـ LED واحد) ─────────────────────────
// بروتوكول WS2812 عند 16 MHz (الدورة 62.5 ns): كل بت يبدأ مرتفعًا ؛ البت 0 ينخفض بعد 6 دورات (375 ns)
// والبت 1 بعد 13 دورة (812 ns) ، وطول البت 19..20 دورة (~1.2 µs). الترتيب: أخضر ، أحمر ، أزرق ، والأعلى أولًا.
// التوقيت بالدورة بالتعليمات ، فالمقاطعات تتوقف أثناء الإرسال (~30 µs فقط).
#if PIN_RGB != 4
#error "Leds.cpp: مشغّل WS2812 مكتوب للدبوس D4 (PORTD4). عدّل المنفذ والبت في ws2812Send_ إن غيّرت PIN_RGB"
#endif

static void ws2812Send_(uint8_t g, uint8_t r, uint8_t b) {
  uint8_t buf[3] = {g, r, b};
  uint8_t sreg = SREG;
  cli();
  for (uint8_t i = 0; i < 3; i++) {
    uint8_t v = buf[i], n = 8;
    asm volatile(
      "1:                      \n\t"
      "sbi  %[port], %[pin]    \n\t"   // t=0  ارتفاع
      "nop                     \n\t"
      "nop                     \n\t"
      "nop                     \n\t"   // t=3
      "sbrs %[v], 7            \n\t"   // البت 1 يقفز فوق الانخفاض المبكر
      "cbi  %[port], %[pin]    \n\t"   // t=6  البت 0: انخفاض (375 ns)
      "nop                     \n\t"
      "nop                     \n\t"
      "nop                     \n\t"
      "nop                     \n\t"
      "nop                     \n\t"
      "nop                     \n\t"
      "cbi  %[port], %[pin]    \n\t"   // t=13 البت 1: انخفاض (812 ns)
      "lsl  %[v]               \n\t"
      "dec  %[n]               \n\t"
      "brne 1b                 \n\t"
      : [v] "+r" (v), [n] "+r" (n)
      : [port] "I" (_SFR_IO_ADDR(PORTD)), [pin] "I" (PORTD4));
  }
  SREG = sreg;
}

static inline uint8_t scale8_(uint8_t c, uint8_t k) { return (uint8_t)(((uint16_t)c * (k + 1)) >> 8); }

void Leds::begin() {
  pinMode(PIN_RGB, OUTPUT);
  digitalWrite(PIN_RGB, LOW);
  bright_ = 50;
  show_(0, 0, 0);
}

void Leds::setBrightness(uint8_t b) {
  bright_ = b;
  force_ = true;                    // أجبر إعادة العرض بالسطوع الجديد
}

void Leds::show_(uint8_t r, uint8_t g, uint8_t b) {
  if (!force_ && r == lastR_ && g == lastG_ && b == lastB_) return;
  force_ = false;
  lastR_ = r; lastG_ = g; lastB_ = b;
  ws2812Send_(scale8_(g, bright_), scale8_(r, bright_), scale8_(b, bright_));
}

void Leds::setMode(uint8_t mode) {
  clearManual();
  setBase(mode);
}

// يغيّر النمط الأساسي فقط دون مسح اللون اليدوي القادم من التطبيق
void Leds::setBase(uint8_t mode) {
  pat_ = PAT_SOLID;
  switch (mode) {
    case MODE_STANDBY:  pat_ = PAT_BREATHE; baseR_ = 148; baseG_ = 0;   baseB_ = 211; break;  // بنفسجي يتنفّس
    case MODE_MANUAL:   baseR_ = 148; baseG_ = 0;   baseB_ = 211; break;                      // بنفسجي
    case MODE_LINE:     baseR_ = 0;   baseG_ = 255; baseB_ = 0;   break;                      // أخضر
    case MODE_OBSTACLE: baseR_ = 255; baseG_ = 200; baseB_ = 0;   break;                      // أصفر
    case MODE_FOLLOW:   baseR_ = 0;   baseG_ = 0;   baseB_ = 255; break;                      // أزرق
    case MODE_DANCE:    baseR_ = 255; baseG_ = 0;   baseB_ = 128; break;                      // يتغير بالرقص
    default: break;
  }
}

// تدرّج ألوان قوس قزح كامل التشبّع: 6 مقاطع ، كل مقطع يمزج لونين متجاورين
void Leds::setHue(uint8_t hue) {
  uint8_t sec = hue / 43, f = (uint8_t)((hue - sec * 43) * 6), q = 255 - f;
  uint8_t r, g, b;
  switch (sec) {
    case 0:  r = 255; g = f;   b = 0;   break;   // أحمر ← أصفر
    case 1:  r = q;   g = 255; b = 0;   break;   // أصفر ← أخضر
    case 2:  r = 0;   g = 255; b = f;   break;   // أخضر ← سماوي
    case 3:  r = 0;   g = q;   b = 255; break;   // سماوي ← أزرق
    case 4:  r = f;   g = 0;   b = 255; break;   // أزرق ← بنفسجي
    default: r = 255; g = 0;   b = q;   break;   // بنفسجي ← أحمر
  }
  setRgb(r, g, b);
}

void Leds::setRgb(uint8_t r, uint8_t g, uint8_t b) {
  pat_ = PAT_SOLID;
  baseR_ = r; baseG_ = g; baseB_ = b;
}

void Leds::setManual(uint8_t r, uint8_t g, uint8_t b, uint32_t ttlMs) {
  manual_ = true;
  manR_ = r; manG_ = g; manB_ = b;
  manHasTtl_ = (ttlMs != 0);
  manUntil_ = millis() + ttlMs;
  manExpired_ = false;
}

void Leds::clearManual() {
  manual_ = false;
  manExpired_ = false;
}

bool Leds::takeManualExpired() {
  bool e = manExpired_;
  manExpired_ = false;
  return e;
}

void Leds::flash(uint8_t r, uint8_t g, uint8_t b, uint16_t ms) {
  flashR_ = r; flashG_ = g; flashB_ = b;
  flashUntil_ = millis() + ms;
}

void Leds::update(uint32_t now) {
  if ((uint32_t)(now - lastMs_) < 40) return;               // 25 مرة/ث كحد أقصى (كل عرض يوقف المقاطعات ~30µs)
  lastMs_ = now;

  // 1) وميض قصير له الأولوية
  if ((int32_t)(flashUntil_ - now) > 0) { show_(flashR_, flashG_, flashB_); return; }

  // 2) تحذير البطارية: وميض أحمر مزدوج كل 3 ثوانٍ
  if (sensors.battLow()) {
    uint16_t t = now % 3000;
    bool on = (t < 80) || (t >= 160 && t < 240);
    if (t < 300) { show_(on ? 255 : 0, 0, 0); return; }
  }

  // 3) لون يدوي من التطبيق
  if (manual_) {
    if (manHasTtl_ && (int32_t)(now - manUntil_) >= 0) {
      manual_ = false;
      manExpired_ = true;
    } else {
      show_(manR_, manG_, manB_);
      return;
    }
  }

  // 4) نمط الوضع
  if (pat_ == PAT_BREATHE) {
    uint16_t t = now % 2500;
    uint16_t tri = t < 1250 ? t : 2500 - t;                 // 0..1250..0
    uint8_t lvl = 15 + (uint32_t)tri * 240UL / 1250UL;      // 15..255
    show_((uint16_t)baseR_ * lvl / 255, (uint16_t)baseG_ * lvl / 255, (uint16_t)baseB_ * lvl / 255);
  } else {
    show_(baseR_, baseG_, baseB_);
  }
}
