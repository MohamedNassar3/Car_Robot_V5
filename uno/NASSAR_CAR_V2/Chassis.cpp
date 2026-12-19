#include "Chassis.h"
#include "Robot.h"
#include "Motors.h"
#include "Gyro.h"
#include "Sonar.h"
#include "Head.h"
#include "Sensors.h"

Chassis chassis;

static inline int16_t absI(int16_t v) { return v < 0 ? -v : v; }
static inline float absF(float v) { return v < 0 ? -v : v; }

// جذر تربيعي صحيح (طريقة نيوتن ، بلا مكتبة الفاصلة العائمة)
static uint16_t isqrt32(uint32_t x) {
  if (x < 2) return (uint16_t)x;
  uint32_t r = x > 65535UL ? 65535UL : x;
  for (;;) {
    uint32_t n = (r + x / r) >> 1;
    if (n >= r) return (uint16_t)r;
    r = n;
  }
}

void Chassis::begin() {
  turning_ = false;
  turnCb_ = 0;
  straightPrev_ = holdValid_ = false;
  guardBlock_ = false;
  gStop_ = P.guardStopCm;
  gSlow_ = P.guardSlowCm;
}

// ───────────────────────── حارس التصادم ─────────────────────────
// يعمل فقط عندما تكون قراءة السونار موثوقة: الرأس للأمام ومستقر منذ فترة وقراءة حديثة.
bool Chassis::guardActive_(uint32_t now) const {
  if (!P.guardOn || guardOff) return false;
  if (!sonar.ok()) return false;
  if (!head.panCentered()) return false;
  if (!head.panSettled(now)) return false;
  if ((uint32_t)(now - head.panReadyAt()) < 200) return false;   // نترك القراءات القديمة تُزاح
  if (!sonar.valid(now, 300)) return false;
  return true;
}

// التباطؤ المريح (سم/ث²) من «سرعة السيارة القصوى» و«مسافة الكبح من أقصى سرعة»: a = v² ÷ (2 × d)
uint16_t Chassis::comfortDecel_() const {
  uint32_t a = (uint32_t)P.topSpeedCms * P.topSpeedCms / (2U * P.brakeCm);
  if (a < 30) a = 30;
  if (a > GUARD_HARD_DECEL) a = GUARD_HARD_DECEL;
  return (uint16_t)a;
}

// حدّا الحارس الآن من السرعة الفعلية المقدّرة v (يُحسبان في كل دورة ويُرسلان للتطبيق):
//   الخطر   = أقل مسافة + v × زمن رد الفعل + v² ÷ (2 × تباطؤ الكبح الفوري)
//   التباطؤ = أقل مسافة + v × زمن رد الفعل + v² ÷ (2 × التباطؤ المريح)
void Chassis::guardLimits_() {
  if (!P.guardDyn) {
    gStop_ = P.guardStopCm;
    gSlow_ = P.guardSlowCm;
    return;
  }
  int32_t v = motors.speedCms();
  if (v < 0) v = 0;                                   // للخلف: الحارس لا يعمل
  uint16_t base = P.guardStopCm + (uint16_t)(v * GUARD_REACT_MS / 1000);   // المقطوع قبل أن يبدأ الكبح فعلًا
  gStop_ = base + (uint16_t)(v * v / (2 * GUARD_HARD_DECEL));
  uint16_t s = base + (uint16_t)(v * v / (2 * (int32_t)comfortDecel_()));
  gSlow_ = (s < gStop_ + GUARD_BAND_MIN) ? gStop_ + GUARD_BAND_MIN : s;
}

// آخر خطوة قبل المحركات: تقييد القيم + الحارس
void Chassis::apply_(int16_t l, int16_t r) {
  uint32_t now = millis();

  int16_t m = absI(l) > absI(r) ? absI(l) : absI(r);
  if (m > 255) {                                  // نحافظ على النسبة بين العجلتين
    l = (int16_t)((int32_t)l * 255 / m);
    r = (int16_t)((int32_t)r * 255 / m);
  }

  guardBlock_ = false;
  bool urgent = false;
  int16_t fwd = (l + r) / 2;                      // المركّبة الأمامية
  if (fwd > 0 && guardActive_(now)) {
    uint16_t d = sonar.cm();
    int16_t limit = 255;
    if (P.guardDyn) {
      int16_t gap = (int16_t)d - P.guardStopCm;
      if (gap <= 0) {
        limit = 0;                                // بلغنا أقل مسافة
        guardBlock_ = true;
      } else {
        // أعلى سرعة يمكن التوقف منها بكبح مريح قبل أقل مسافة:  gap = v·t + v²÷(2a)  ⇒  v = √((a·t)² + 2·a·gap) − a·t
        uint16_t a = comfortDecel_();
        uint16_t at = (uint16_t)((uint32_t)a * GUARD_REACT_MS / 1000);       // سم/ث
        int16_t vAllow = (int16_t)isqrt32((uint32_t)at * at + 2UL * a * (uint16_t)gap) - (int16_t)at;
        if (d <= gStop_ && motors.speedCms() > vAllow + GUARD_OVERSPEED) {
          limit = 0;                              // ظهر عائق قريب والسيارة أسرع من أن تتباطأ بهدوء: كبح فوري
          guardBlock_ = true;
        } else {
          limit = motors.pwmForCms(vAllow);
          if (limit < GUARD_CREEP_PWM) limit = GUARD_CREEP_PWM;   // اقتراب بطيء حتى أقل مسافة
        }
      }
    } else {
      // الوضع الثابت (كما في الإصدار 2.0): تباطؤ خطي بين مسافة التباطؤ ومسافة التوقف
      if (d <= P.guardStopCm) {
        limit = 0;
        guardBlock_ = true;
      } else if (d < P.guardSlowCm) {
        limit = GUARD_CREEP_PWM + (int16_t)((int32_t)(255 - GUARD_CREEP_PWM) * (d - P.guardStopCm) /
                                             (P.guardSlowCm - P.guardStopCm));
      }
    }
    if (fwd > limit) {
      int16_t cut = fwd - limit;                  // نخفض العجلتين معًا ونُبقي فرق الانعطاف
      l -= cut;
      r -= cut;
      urgent = true;                              // تخفيض الحارس فوري لا ينتظر زمن التوقف المريح
    }
  }
  motors.setTarget(l, r, urgent);
}

// ───────────────────────── الأوامر ─────────────────────────
void Chassis::drive(int16_t thr, int16_t steer) {
  if (turning_) return;
  uint32_t now = millis();
  if (thr > 255) thr = 255; else if (thr < -255) thr = -255;
  if (steer > 255) steer = 255; else if (steer < -255) steer = -255;

  int16_t as = absI(steer);
  bool straight = (thr != 0) && (as <= STEER_DEADZONE);

  if (straight && P.holdHeading && gyro.ok() && !sensors.lifted()) {
    if (!straightPrev_) {                         // بداية خط مستقيم جديد
      straightPrev_ = true;
      straightSince_ = now;
      holdValid_ = false;
    }
    if (!holdValid_) {
      // نلتقط الاتجاه المرجعي بعدما يهدأ الدوران (أو بعد 300ms)
      if (absF(gyro.rate()) < HOLD_LATCH_DPS || (uint32_t)(now - straightSince_) > 300) {
        holdYaw_ = gyro.yaw();
        holdValid_ = true;
      }
    }
    float corr = 0;
    if (holdValid_) {
      corr = HOLD_KP * (gyro.yaw() - holdYaw_);   // موجب = انحرفنا يمينًا ⇒ نسرّع اليمنى
      if (corr > HOLD_MAX) corr = HOLD_MAX;
      if (corr < -HOLD_MAX) corr = -HOLD_MAX;
    }
    int16_t c = (int16_t)corr;
    apply_(thr - c, thr + c);
    return;
  }

  straightPrev_ = false;
  holdValid_ = false;
  if (thr == 0 && as <= STEER_DEADZONE) {
    motors.setTarget(0, 0);
    guardBlock_ = false;
    return;
  }
  // دوران/انعطاف (steer>0: اليسرى أسرع ⇒ يمين)
  int16_t l = thr + steer, r = thr - steer;
  int16_t m = absI(l) > absI(r) ? absI(l) : absI(r);
  if (m > 255) { l = (int16_t)((int32_t)l * 255 / m); r = (int16_t)((int32_t)r * 255 / m); }
  // منعطف حاد بسرعة: التسارع الجانبي ∝ السرعة الأمامية × سرعة الدوران. إن تجاوز الحدّ نخفّض العجلتين بالنسبة نفسها
  // (√ لأن التسارع الجانبي يتناسب مع مربّع المعامل) فيبقى نصف قطر المنعطف كما هو وتقلّ السرعة فقط.
  uint32_t vw = (uint32_t)absI(l + r) * (uint32_t)absI(l - r) / 4;
  if (vw > TURN_LAT_LIMIT) {
    uint16_t k = isqrt32((uint32_t)TURN_LAT_LIMIT * 65536UL / vw);   // × 256
    l = (int16_t)((int32_t)l * k / 256);
    r = (int16_t)((int32_t)r * k / 256);
  }
  apply_(l, r);
}

void Chassis::wheels(int16_t left, int16_t right) {
  if (turning_) return;
  straightPrev_ = false;
  holdValid_ = false;
  apply_(left, right);
}

void Chassis::stop() {
  if (turning_) return;
  straightPrev_ = false;
  holdValid_ = false;
  guardBlock_ = false;
  motors.setTarget(0, 0);
}

void Chassis::halt() {
  if (turning_) finishTurn_(2);
  straightPrev_ = false;
  holdValid_ = false;
  guardBlock_ = false;
  motors.stopNow();
}

// ───────────────────────── اللفّ بزاوية ─────────────────────────
bool Chassis::turnBy(int16_t deg, uint8_t speed, uint16_t timeoutMs, void (*cb)(uint8_t)) {
  if (turning_) return false;
  if (deg == 0) {
    if (cb) cb(1);
    return true;
  }
  turning_ = true;
  turnCb_ = cb;
  turnStart_ = millis();
  turnSpeed_ = speed ? speed : TURN_DEFAULT_PWM;
  turnTimeout_ = timeoutMs ? timeoutMs : TURN_TIMEOUT_MS;
  turnDir_ = deg > 0 ? 1 : -1;
  turnUseGyro_ = gyro.ok();
  turnTarget_ = gyro.yaw() + (float)deg;
  turnOk_ = 0;
  turnFallbackMs_ = (uint32_t)absI(deg) * TURN_MS_PER_DEG;
  straightPrev_ = false;
  holdValid_ = false;
  guardBlock_ = false;
  return true;
}

void Chassis::cancelTurn() {
  if (turning_) finishTurn_(2);
}

void Chassis::finishTurn_(uint8_t code) {
  turning_ = false;
  motors.stopNow();
  void (*cb)(uint8_t) = turnCb_;
  turnCb_ = 0;
  if (cb) cb(code);
}

void Chassis::update(uint32_t now) {
  guardLimits_();
  if (!turning_) return;
  uint32_t el = now - turnStart_;
  if (el > turnTimeout_) { finishTurn_(3); return; }

  if (turnUseGyro_ && gyro.ok()) {
    float err = turnTarget_ - gyro.yaw();         // موجب = يلزمنا لفّ يمينًا
    float ae = absF(err);
    int8_t dir = err > 0 ? 1 : -1;
    float w = gyro.rate() * dir;                  // سرعة الدوران المقيسة نحو الهدف (موجب = نقترب)
    float coast = w > 0 ? w * TURN_COAST_S : 0;   // الزاوية التي ستقطعها السيارة بعد الكبح بقصورها الذاتي
    if (ae <= TURN_TOL_DEG + coast) {
      motors.stopNow();                           // وصلنا (أو سنصل بالقصور الذاتي): فرملة وانتظار هدوء الدوران
      if (ae <= TURN_TOL_DEG && absF(gyro.rate()) < 40.0f) {
        if (++turnOk_ >= 3) finishTurn_(1);
      }
      return;
    }
    turnOk_ = 0;
    // منحنى تباطؤ بالجذر التربيعي: السرعة ∝ √(الزاوية الباقية) ⇒ تباطؤ دوراني ثابت حتى الهدف
    uint16_t ae10 = ae > 6000.0f ? 60000U : (uint16_t)(ae * 10.0f);
    uint16_t k = isqrt32((uint32_t)ae10 * 65536UL / (uint16_t)(TURN_TAPER_DEG * 10));   // √(ae ÷ taper) × 256
    if (k > 256) k = 256;
    int16_t spd = (turnSpeed_ <= TURN_MIN_PWM)
                    ? turnSpeed_
                    : (int16_t)(TURN_MIN_PWM + (int32_t)(turnSpeed_ - TURN_MIN_PWM) * k / 256);
    // استباق بسرعة الدوران المقيسة: إن كانت زاوية التوقف (ω² ÷ 2α) تبلغ الهدف ننزل إلى أقل سرعة الآن
    if (w > 0 && w * w / (2.0f * TURN_BRAKE_DPS2) >= ae - TURN_TOL_DEG && spd > TURN_MIN_PWM) spd = TURN_MIN_PWM;
    motors.setTarget(dir * spd, -dir * spd);      // يمين: اليسرى للأمام واليمنى للخلف (التسارع الدوراني في Motors)
  } else {
    // الجيرو غير متاح: لفّ بالزمن (تقريبي)
    if (el >= turnFallbackMs_) { finishTurn_(1); return; }
    motors.setTarget(turnDir_ * turnSpeed_, -turnDir_ * turnSpeed_);
  }
}
