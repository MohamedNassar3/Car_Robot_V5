#include "Robot.h"
#include "Motors.h"
#include "Leds.h"
#include "Sensors.h"
#include <avr/pgmspace.h>
#include <avr/eeprom.h>
#include <util/crc16.h>
#include <stddef.h>

Params P;

void paramsDefaults() {
  P.maxSpeed    = 255;
  P.guardOn     = true;
  P.guardStopCm = 15;
  P.guardSlowCm = 40;
  P.telemHz     = 0;       // متوقف افتراضيًا (التطبيق يفعّله عند الاتصال)
  P.ramp        = true;
  P.ledBright   = 50;
  P.lineS       = 250;
  P.deadmanMs   = 500;
  P.obstacleCm  = 25;
  P.autoSpeed   = 130;
  P.lineSpeed   = 100;
  P.holdHeading = true;
  P.guardDyn    = true;
  P.topSpeedCms = 60;      // السيارة بأربعة محركات TT وبطارية 7.4V: نحو 0.6 م/ث (زر «قياس السرعة القصوى» يضبطها)
  P.brakeCm     = 12;      // ⇒ تباطؤ مريح 60²÷(2×12) = 150 سم/ث²
  P.launchMs    = LAUNCH_MS_DEFAULT;
  P.stopMs      = STOP_MS_DEFAULT;
  P.turnMs      = TURN_MS_DEFAULT;
}

void paramsApply() {
  motors.setMaxSpeed(P.maxSpeed);
  motors.setRamp(P.ramp);
  motors.setTimes(P.launchMs, P.stopMs, P.turnMs);
  motors.setTopSpeed(P.topSpeedCms);
  leds.setBrightness(P.ledBright);
  sensors.setLineS(P.lineS);
}

// جدول المعاملات (رقم المعامل = الموضع + 1): عنوان الحقل ، الحدّان ، والنوع (0 تشغيل/إيقاف ، 1 بايت ، 2 كلمة)
struct ParamDef { void *ptr; uint16_t lo, hi; uint8_t kind; };
static const ParamDef PARAMS[] PROGMEM = {
  { &P.maxSpeed,    0,  255, 1 },   //  1
  { &P.guardOn,     0,    1, 0 },   //  2
  { &P.guardStopCm, 5,  100, 1 },   //  3
  { &P.guardSlowCm, 10, 250, 1 },   //  4  (الحدّ الأدنى الفعلي: مسافة التوقف + 5)
  { &P.telemHz,     0,   20, 1 },   //  5
  { &P.ramp,        0,    1, 0 },   //  6
  { &P.ledBright,   0,  255, 1 },   //  7
  { &P.lineS,       20, 600, 2 },   //  8
  { &P.deadmanMs,  100, 5000, 2 },  //  9
  { &P.obstacleCm,  10, 100, 1 },   // 10
  { &P.autoSpeed,   60, 255, 1 },   // 11
  { &P.lineSpeed,   50, 255, 1 },   // 12
  { &P.holdHeading, 0,    1, 0 },   // 13
  { 0,              0,    0, 0 },   // 14  محجوز (أُزيل مع توافق التطبيق القديم)
  { &P.guardDyn,    0,    1, 0 },   // 15
  { &P.topSpeedCms, 20, 250, 1 },   // 16
  { &P.brakeCm,     3,  100, 1 },   // 17
  { &P.launchMs,    50, 2000, 2 },  // 18
  { &P.stopMs,      30, 1500, 2 },  // 19
  { &P.turnMs,      50, 1500, 2 },  // 20
};
#define PARAM_COUNT (sizeof(PARAMS) / sizeof(PARAMS[0]))

static bool def_(uint8_t id, ParamDef &d) {
  if (id < 1 || id > PARAM_COUNT) return false;
  memcpy_P(&d, &PARAMS[id - 1], sizeof(d));
  return d.ptr != 0;
}

static int32_t read_(const ParamDef &d) {
  return d.kind == 2 ? *(uint16_t *)d.ptr : *(uint8_t *)d.ptr;
}

// القيمة ضمن مداها ثم تُكتب في الحقل
static void store_(uint8_t id, const ParamDef &d, int32_t v) {
  if (d.kind == 0) v = (v != 0);
  else {
    int32_t lo = (id == 4) ? P.guardStopCm + 5 : d.lo;        // مسافة التباطؤ تبقى أبعد من التوقف
    v = v < lo ? lo : (v > d.hi ? d.hi : v);
  }
  if (d.kind == 2) *(uint16_t *)d.ptr = (uint16_t)v;
  else             *(uint8_t *)d.ptr = (uint8_t)v;
  if (id == 3 && P.guardSlowCm < P.guardStopCm + 5) P.guardSlowCm = P.guardStopCm + 5;
}

bool paramGet(uint8_t id, int32_t &v) {
  ParamDef d;
  if (!def_(id, d)) return false;
  v = read_(d);
  return true;
}

// ═════════════════════════════════════════════════════════════════════
//  الحفظ في EEPROM: نسختان متناوبتان (A/B) لكلٍّ منهما رقم تسلسل وCRC16.
//  الحفظ يكتب دائمًا في النسخة الأقدم ، فإن انقطعت الكهرباء أثناء الكتابة تبقى الأحدث سليمة.
//  الكتابة بايتًا بايتًا عبر paramsService ، ولا يُكتب إلا البايت الذي تغيّر: الحلقة لا تنتظر أبدًا
//  (كتابة بايت في EEPROM تستغرق ~3.4 ms يكملها العتاد وحده بينما يتابع البرنامج عمله).
//  شكل النسخة: 'N' ، رقم التخطيط ، حجم Params ، رقم التسلسل ، ثم Params ، ثم CRC16 (البايت المنخفض أولًا)
// ═════════════════════════════════════════════════════════════════════
#define EE_SLOT0       32          // نترك أول العناوين فارغة (الأكثر تعرضًا للتلف عند انخفاض الجهد)
#define EE_SLOT1       96
#define EE_MAGIC       'N'
#define EE_LAYOUT      1           // زِده كلما تغيّر شكل struct Params (فتُهمل النسخ القديمة وتُستعمل القيم الافتراضية)
#define EE_HDR         4
#define EE_BODY        (EE_HDR + sizeof(Params))
#define EE_TOTAL       (EE_BODY + 2)
#define EE_SAVE_DELAY  2000        // نحفظ بعد ثانيتين من آخر تغيير (تحريك منزلقة يرسل قيمًا متتالية)

static uint8_t  eeSlot_ = 1;       // النسخة السليمة الأحدث ؛ الحفظ التالي يذهب إلى الأخرى
static uint8_t  eeSeq_ = 0;
static bool     dirty_ = false;
static uint32_t dirtyAt_ = 0;
static uint8_t  wPos_ = 0xFF;      // البايت التالي في حفظ جارٍ (0xFF = لا حفظ)
static uint8_t  wSeq_ = 0;
static uint16_t wCrc_ = 0;

static inline uint8_t *slotPtr_(uint8_t s, uint8_t i) {
  return (uint8_t *)(uintptr_t)((s ? EE_SLOT1 : EE_SLOT0) + i);
}

// البايت رقم i من النسخة. إعدادا الجلسة (الحارس ومعدل الحالة) يُحفظان بقيمة الإقلاع دائمًا.
static uint8_t img_(uint8_t i) {
  if (i == 0) return EE_MAGIC;
  if (i == 1) return EE_LAYOUT;
  if (i == 2) return (uint8_t)sizeof(Params);
  if (i == 3) return wSeq_;
  uint8_t k = (uint8_t)(i - EE_HDR);
  if (k == offsetof(Params, guardOn)) return 1;
  if (k == offsetof(Params, telemHz)) return 0;
  return ((const uint8_t *)&P)[k];
}

static void markDirty_() {
  dirty_ = true;
  dirtyAt_ = millis();
  wPos_ = 0xFF;                    // حفظ جارٍ صار قديمًا: يبدأ من جديد بعد المهلة (النسخة الأحدث لم تُمسّ)
}

bool paramSet(uint8_t id, int32_t v) {
  ParamDef d;
  if (!def_(id, d)) return false;
  int32_t old = read_(d);
  uint8_t oldSlow = P.guardSlowCm;
  store_(id, d, v);
  paramsApply();
  if (id != 2 && id != 5 && (read_(d) != old || P.guardSlowCm != oldSlow)) markDirty_();
  return true;
}

static bool slotOk_(uint8_t s, uint8_t &seq) {
  if (eeprom_read_byte(slotPtr_(s, 0)) != EE_MAGIC || eeprom_read_byte(slotPtr_(s, 1)) != EE_LAYOUT ||
      eeprom_read_byte(slotPtr_(s, 2)) != sizeof(Params)) return false;
  uint16_t c = 0xFFFF;
  for (uint8_t i = 0; i < EE_BODY; i++) c = _crc16_update(c, eeprom_read_byte(slotPtr_(s, i)));
  seq = eeprom_read_byte(slotPtr_(s, 3));
  return c == eeprom_read_word((const uint16_t *)slotPtr_(s, EE_BODY));
}

bool paramsLoad() {
  uint8_t q0 = 0, q1 = 0;
  bool v0 = slotOk_(0, q0), v1 = slotOk_(1, q1);
  if (!v0 && !v1) return false;                    // لا نسخة سليمة: تبقى القيم الافتراضية
  uint8_t s = (v0 && v1) ? ((int8_t)(q1 - q0) > 0 ? 1 : 0) : (v1 ? 1 : 0);
  eeSlot_ = s;
  eeSeq_ = s ? q1 : q0;
  eeprom_read_block(&P, slotPtr_(s, EE_HDR), sizeof(Params));
  for (uint8_t id = 1; id <= PARAM_COUNT; id++) { // نتحقق من مدى كل قيمة (قد تتغير الحدود بين الإصدارات)
    ParamDef d;
    if (def_(id, d)) store_(id, d, read_(d));
  }
  P.guardOn = true;                                // الحارس يعمل دائمًا عند الإقلاع
  P.telemHz = 0;                                   // صامت حتى يتصل التطبيق
  return true;
}

void paramsReset() {
  uint8_t t = P.telemHz;                           // يبقى إرسال الحالة للتطبيق المتصل كما هو
  wPos_ = 0xFF;
  dirty_ = false;
  eeprom_update_byte(slotPtr_(0, 0), 0xFF);        // نمسح علامتي النسختين ⇒ الإقلاع القادم بالقيم الافتراضية
  eeprom_update_byte(slotPtr_(1, 0), 0xFF);        // (أمر يدوي نادر: ننتظر الكتابة ~7 ms)
  eeSlot_ = 1;
  eeSeq_ = 0;
  paramsDefaults();
  P.telemHz = t;
  paramsApply();
}

void paramsService(uint32_t now) {
  if (wPos_ == 0xFF) {
    // بإشارة: التغيير قد يحدث بعد لحظة بدء الدورة (now) فيكون الفرق سالبًا
    if (!dirty_ || (int32_t)(now - dirtyAt_) < (int32_t)EE_SAVE_DELAY) return;
    dirty_ = false;
    wSeq_ = (uint8_t)(eeSeq_ + 1);
    uint16_t c = 0xFFFF;
    for (uint8_t i = 0; i < EE_BODY; i++) c = _crc16_update(c, img_(i));
    wCrc_ = c;
    wPos_ = 0;
  }
  const uint8_t s = eeSlot_ ^ 1;
  while (wPos_ < EE_TOTAL && eeprom_is_ready()) {
    uint8_t b = wPos_ < EE_BODY ? img_(wPos_) : (wPos_ == EE_BODY ? (uint8_t)wCrc_ : (uint8_t)(wCrc_ >> 8));
    uint8_t *a = slotPtr_(s, wPos_++);
    if (eeprom_read_byte(a) != b) {
      eeprom_write_byte(a, b);                     // يبدأ الكتابة ويعود فورًا ؛ البايت التالي في دورة لاحقة
      break;
    }
  }
  if (wPos_ >= EE_TOTAL && eeprom_is_ready()) {    // اكتملت النسخة: صارت هي الأحدث
    eeSlot_ = s;
    eeSeq_ = wSeq_;
    wPos_ = 0xFF;
  }
}
