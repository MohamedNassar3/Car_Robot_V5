#include "Motors.h"
#include "Sensors.h"

Motors motors;

// فاصلة ثابتة: القيم الداخلية = PWM × 128 (تتسع في 16 بت: ±32640)
#define DEADQ    (MOTOR_DEADBAND_PWM * 128)
#define MAXQ     (255 * 128)
#define SPAN     (255 - MOTOR_DEADBAND_PWM)

static inline int16_t abs16(int16_t v) { return v < 0 ? -v : v; }

// خطوة نحو الهدف لا تتجاوزه
static int16_t __attribute__((noinline)) approach(int16_t cur, int16_t tgt, uint16_t step) {
  int32_t c = cur;
  if (c < tgt) { c += step; if (c > tgt) c = tgt; }
  else if (c > tgt) { c -= step; if (c < tgt) c = tgt; }
  return (int16_t)c;
}

// هل يكبر المقدار (بالاتجاه نفسه) أم يصغر/ينعكس؟
static bool __attribute__((noinline)) growing(int16_t cur, int16_t tgt) {
  if (cur > 0) return tgt > cur;
  if (cur < 0) return tgt < cur;
  return tgt != 0;
}

void Motors::begin() {
  pinMode(PIN_MOTOR_STBY, OUTPUT);
  digitalWrite(PIN_MOTOR_STBY, LOW);
  pinMode(PIN_MOTOR_PWMA, OUTPUT);
  pinMode(PIN_MOTOR_PWMB, OUTPUT);
  pinMode(PIN_MOTOR_AIN, OUTPUT);
  pinMode(PIN_MOTOR_BIN, OUTPUT);
  analogWrite(PIN_MOTOR_PWMA, 0);
  analogWrite(PIN_MOTOR_PWMB, 0);
  tgtL_ = tgtR_ = curL_ = curR_ = 0;
  wL_ = wR_ = 0;
  v_ = w_ = vEst_ = 0;
  launchT_ = 0;
  urgent_ = false;
  wStby_ = true;
  dirty_ = true;
  lastMs_ = millis();
  lastActiveMs_ = lastMs_ - BRAKE_HOLD_MS - 1;
}

// الأزمنة ← معدلات بوحدة (PWM × 128) لكل مللي ثانية
void Motors::setTimes(uint16_t launchMs, uint16_t stopMs, uint16_t turnMs) {
  // الإقلاع: منحنى S (التسارع يرتفع خلال jerk) ثم تسارع ثابت ؛ المدة من منطقة الخمول إلى 255 = launchMs
  uint16_t j = LAUNCH_JERK_MS;
  if (j > launchMs / 2) j = launchMs / 2;
  jerkMs_ = j ? j : 1;
  rUp_   = (uint16_t)((uint32_t)SPAN * 128 / (launchMs - j / 2));
  rDown_ = (uint16_t)((uint32_t)SPAN * 128 / stopMs);   // من 255 إلى حافة الخمول (تحتها القفز إلى الصفر)
  rTurn_ = (uint16_t)((uint32_t)MAXQ / turnMs);
}

int16_t Motors::scale_(int16_t v) const {
  if (v > 255) v = 255;
  else if (v < -255) v = -255;
  return (int16_t)(((int32_t)v * maxSpeed_) / 255);
}

void Motors::setTarget(int16_t left, int16_t right, bool urgent) {
  tgtL_ = scale_(left);
  tgtR_ = scale_(right);
  urgent_ = urgent;
}

void Motors::stopNow() {
  bool was = (curL_ | curR_ | tgtL_ | tgtR_) != 0;
  tgtL_ = tgtR_ = curL_ = curR_ = 0;
  v_ = w_ = 0;
  launchT_ = 0;
  urgent_ = false;
  if (was) lastActiveMs_ = millis();
  dirty_ = true;
  write_();
}

// ───────────────────────── نموذج السرعة ─────────────────────────
// سرعة أمامية (سم/ث × 256) لقيمة PWM: خطية فوق منطقة الخمول حتى «السرعة القصوى» عند 255 ، مصحَّحة بجهد البطارية
int32_t Motors::cms256_(int16_t pwm) const {
  int16_t a = abs16(pwm);
  if (a <= MOTOR_DEADBAND_PWM) return 0;
  int32_t v = (int32_t)(a - MOTOR_DEADBAND_PWM) * topCms_ * battK_ / SPAN;
  return pwm < 0 ? -v : v;
}

int16_t Motors::pwmForCms(int16_t cms) const {
  if (cms <= 0) return 0;
  int32_t p = MOTOR_DEADBAND_PWM + (int32_t)cms * SPAN * 256L / ((int32_t)topCms_ * battK_);
  return p > 255 ? 255 : (int16_t)p;
}

// ───────────────────────── الحلقة ─────────────────────────
void Motors::update(uint32_t now) {
  uint32_t dtl = now - lastMs_;
  if (dtl > 0) {
    lastMs_ = now;
    const uint8_t dt = dtl > 30 ? 30 : (uint8_t)dtl;        // لا نقفز بعد توقف طويل
    const int16_t tv = (tgtL_ + tgtR_) * 64;                 // الهدف: أمامي (× 128)
    const int16_t tw = (tgtL_ - tgtR_) * 64;                 //        ودوران

    if (!ramp_) {
      v_ = tv; w_ = tw; launchT_ = 0;
    } else {
      // ── المركّبة الأمامية: إقلاع بمنحنى S ، وتوقف بتباطؤ ثابت ، وتخفيض الحارس فوري ──
      if (growing(v_, tv)) {
        if (abs16(v_) < DEADQ && abs16(tv) > DEADQ) v_ = tv > 0 ? DEADQ : -DEADQ;   // تجاوز منطقة الخمول
        uint16_t t0 = launchT_;                              // التسارع يرتفع خطيًا خلال jerkMs_ ثم يثبت
        launchT_ = (t0 + dt > jerkMs_) ? jerkMs_ : t0 + dt;
        uint16_t step = (uint16_t)((uint32_t)rUp_ * dt * (t0 + launchT_) / (2U * jerkMs_));
        v_ = approach(v_, tv, step ? step : 1);
      } else {
        launchT_ = 0;
        if (urgent_ && v_ > 0 && tv < v_) {
          v_ = tv;                                           // الحارس: لا ننتظر زمن التوقف المريح
        } else {
          v_ = approach(v_, tv, rDown_ * dt);
          // تحت منطقة الخمول لا تتحرك العجلات أصلًا: نقفز إلى الهدف (أو إلى الصفر إن كان الهدف معاكسًا)
          if (abs16(v_) < DEADQ) {
            if (abs16(tv) < DEADQ) v_ = tv;
            else if ((tv > 0) != (v_ > 0)) v_ = 0;
          }
        }
      }
      // ── مركّبة الدوران: تسارع دوراني مستقل ، وإنهاء الدوران أسرع ──
      const bool wg = growing(w_, tw);
      if (wg && abs16(w_) < DEADQ && abs16(tw) > DEADQ && abs16(v_) < DEADQ) w_ = tw > 0 ? DEADQ : -DEADQ;   // دوران بالمكان
      w_ = approach(w_, tw, rTurn_ * (wg ? 1U : (unsigned)TURN_STOP_FACTOR) * dt);
      if (!wg && abs16(v_) < DEADQ && abs16(w_) < DEADQ && abs16(tw) < DEADQ) w_ = tw;
    }

    // الخلط إلى العجلتين مع الحفاظ على النسبة (بنصف الوحدة ليبقى في 16 بت)
    int16_t l = v_ / 2 + w_ / 2, r = v_ / 2 - w_ / 2;      // PWM × 64
    int16_t m = abs16(l) > abs16(r) ? abs16(l) : abs16(r);
    if (m > MAXQ / 2) { l = (int16_t)((int32_t)l * (MAXQ / 2) / m); r = (int16_t)((int32_t)r * (MAXQ / 2) / m); }
    curL_ = (l + (l >= 0 ? 32 : -32)) / 64;
    curR_ = (r + (r >= 0 ? 32 : -32)) / 64;

    // جهد البطارية يغيّر السرعة القصوى: تصحيح بنسبة الجهد الفعلي إلى الاسمي (ضمن ±20%)
    float bv = sensors.battV();
    int16_t k = bv < 5.0f ? 256 : (int16_t)(bv * (256.0f / BATT_NOMINAL_V));
    battK_ = k < 205 ? 205 : (k > 307 ? 307 : k);

    // السرعة الفعلية المقدّرة: السيارة تتبع خرج المحركات (المركّبة الأمامية) بتأخر القصور الذاتي
    int32_t vc = cms256_((v_ + (v_ >= 0 ? 64 : -64)) / 128);
    int32_t av = vc < 0 ? -vc : vc, ae = vEst_ < 0 ? -vEst_ : vEst_;
    uint8_t tau = av > ae ? SPEED_TAU_UP_MS : SPEED_TAU_DOWN_MS;   // تسارع أبطأ من الكبح
    vEst_ += (vc - vEst_) * dt / tau;
  }
  write_();
}

void Motors::write_() {
  uint32_t now = millis();
  bool active = (curL_ != 0) || (curR_ != 0);
  if (active || tgtL_ != 0 || tgtR_ != 0) lastActiveMs_ = now;
  bool standby = !active && (now - lastActiveMs_ > BRAKE_HOLD_MS);

  if (!dirty_ && curL_ == wL_ && curR_ == wR_ && standby == wStby_) return;
  dirty_ = false;
  wL_ = curL_;
  wR_ = curR_;
  wStby_ = standby;

  if (standby) {                          // خمول: لا استهلاك ولا صفير
    analogWrite(PIN_MOTOR_PWMA, 0);
    analogWrite(PIN_MOTOR_PWMB, 0);
    digitalWrite(PIN_MOTOR_STBY, LOW);
    return;
  }
  digitalWrite(PIN_MOTOR_STBY, HIGH);

  // القيم المنطقية (يسار/يمين) مع خيارات تصحيح العتاد من Config.h
  int16_t l = MOTOR_INVERT_LEFT  ? -curL_ : curL_;
  int16_t r = MOTOR_INVERT_RIGHT ? -curR_ : curR_;
#if MOTOR_SWAP_SIDES
  int16_t a = l, b = r;                   // A تقود اليسار و B تقود اليمين
#else
  int16_t a = r, b = l;                   // الأصل: A = يمين ، B = يسار
#endif
  digitalWrite(PIN_MOTOR_AIN, a >= 0 ? HIGH : LOW);
  analogWrite(PIN_MOTOR_PWMA, a < 0 ? -a : a);
  digitalWrite(PIN_MOTOR_BIN, b >= 0 ? HIGH : LOW);
  analogWrite(PIN_MOTOR_PWMB, b < 0 ? -b : b);
}
