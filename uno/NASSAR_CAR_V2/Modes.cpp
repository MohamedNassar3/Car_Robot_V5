#include "Modes.h"
#include "Protocol.h"
#include "Chassis.h"
#include "Motors.h"
#include "Sonar.h"
#include "Sensors.h"
#include "Head.h"
#include "Leds.h"
#include <avr/pgmspace.h>

Modes modes;

// ═════════════════════════════════════════════════════════════════════
//  مجسّ المسافة: يحرّك الرأس إلى زاوية، ينتظر استقراره، ثم ينتظر قياسات
//  جديدة (بعد مسح القديم) ويعطينا مسافة موثوقة. بلا أي انتظار حاجب.
// ═════════════════════════════════════════════════════════════════════
struct Probe {
  uint8_t  st;      // 0 خامل ، 1 الرأس يتحرك ، 2 ننتظر القياسات
  uint32_t t;
  uint16_t cm;
  bool     ok;      // false = لم نحصل على قياس صالح

  void start(int16_t angle) {
    head.pan(angle);
    st = 1;
    ok = false;
  }

  // true عند اكتمال القياس (النتيجة في cm و ok)
  bool update(uint32_t now) {
    if (st == 1) {
      if (head.panSettled(now)) {
        sonar.invalidate();          // كل ما قبل هذه اللحظة قياسات رأس متحرك: نتجاهله
        sonar.requestNow(now);
        t = now;
        st = 2;
      }
    } else if (st == 2) {
      if (sonar.fresh() >= PROBE_SETTLE_SAMPLES) {
        cm = sonar.cm();
        ok = true;
        st = 0;
        return true;
      }
      if ((uint32_t)(now - t) > PROBE_TIMEOUT_MS) {
        ok = false;
        cm = sonar.ok() ? SONAR_FAR_CM : 0;     // حساس معطّل = نعتبره مسدودًا (الأحذر)
        st = 0;
        return true;
      }
    }
    return false;
  }
};

static Probe probe = {0, 0, SONAR_FAR_CM, false};

// ═════════════════════════════════════════════════════════════════════
//  الرقص على إيقاع 120 نبضة في الدقيقة. النقرة = 125ms (ربع نبضة) ، ونصف النبضة = نقرتان.
//  كل خطوة بايتان فقط: [الحركة 4 بتات][الرأس 4 بتات] ، [الضوء 3 بتات][المدة بأنصاف النبضات −1 : 5 بتات]
//  والحركة والرأس والضوء «أنماط» تتبدّل مع الإيقاع نفسه ، فيكفي جدول قصير لعرض يقارب دقيقة.
//  كل مقطع متوازن: كل حركة إلى الأمام أو دوران يقابله مثله عكسه ، فتعود السيارة قرب مكانها.
// ═════════════════════════════════════════════════════════════════════
// الحركات: سرعة العجلتين اليسرى واليمنى (% من DANCE_SPEED) + التبدّل كل نصف نبضة: 0 بلا ، 1 عكس الاتجاه ، 2 تبديل العجلتين
enum { MV_STILL = 0, MV_FWD, MV_BACK, MV_SPIN_R, MV_SPIN_L, MV_WIGGLE, MV_SHIMMY, MV_ZIG_F, MV_ZIG_B,
       MV_ARC_R, MV_ARC_L, MV_FAST_R, MV_FAST_L, MV_WIGGLE_S, MV_CREEP_F, MV_CREEP_B };
static const int8_t MOVES[16][3] PROGMEM = {
  {   0,    0, 0 },   // ثبات
  {  70,   70, 0 },   // أمام
  { -70,  -70, 0 },   // خلف
  {  85,  -85, 0 },   // دوران يمين
  { -85,   85, 0 },   // دوران يسار
  {  80,  -80, 1 },   // هزّ: يمين/يسار مع الإيقاع
  {  70,   70, 1 },   // خطوة أمام/خلف مع الإيقاع
  {  95,   35, 2 },   // متعرّج للأمام
  { -95,  -35, 2 },   // متعرّج للخلف
  {  95,   45, 0 },   // قوس يمين
  {  45,   95, 0 },   // قوس يسار
  { 100, -100, 0 },   // دوران سريع يمين
  {-100,  100, 0 },   // دوران سريع يسار
  {  60,  -60, 1 },   // هزّ خفيف
  {  50,   50, 0 },   // تقدّم بطيء
  { -50,  -50, 0 },   // تراجع بطيء
};
// الرأس (الزاوية الأصغر = يمين)
enum { HD_HOLD = 0, HD_CENTER, HD_RIGHT, HD_LEFT, HD_SWING, HD_SHAKE, HD_SWEEP_L, HD_SWEEP_R,
       HD_COUNTER, HD_BOB, HD_PEEK_R, HD_PEEK_L, HD_LOOK, HD_FAR_R, HD_FAR_L, HD_WIDE };
// الضوء
enum { LD_KEEP = 0, LD_RAINBOW, LD_FLASH, LD_STROBE, LD_NEXT, LD_PULSE, LD_DIM, LD_WHITE };

#define DS(mv, hd, ld, hb)  (uint8_t)(((mv) << 4) | (hd)), (uint8_t)(((ld) << 5) | ((hb) - 1))

static const uint8_t DANCE[] PROGMEM = {
  // 1) مرحبا (9.5 ث): يلتفت للجمهور ، يهتزّ ، يدور ويعود ، خطوة للأمام وللخلف ، «أهلًا أهلًا»
  DS(MV_STILL,    HD_SWING,   LD_RAINBOW, 8),  DS(MV_WIGGLE_S, HD_COUNTER, LD_FLASH,   8),
  DS(MV_SPIN_R,   HD_SWEEP_L, LD_RAINBOW, 6),  DS(MV_SPIN_L,   HD_SWEEP_R, LD_RAINBOW, 6),
  DS(MV_CREEP_F,  HD_BOB,     LD_NEXT,    4),  DS(MV_CREEP_B,  HD_BOB,     LD_NEXT,    4),
  DS(MV_STILL,    HD_SHAKE,   LD_STROBE,  4),
  // 2) هزّ (11.5 ث): الجسم يهتزّ والرأس عكسه كأنه ينظر إليك
  DS(MV_WIGGLE,   HD_COUNTER, LD_FLASH,  12),  DS(MV_SHIMMY,   HD_BOB,     LD_RAINBOW, 8),
  DS(MV_WIGGLE,   HD_SHAKE,   LD_STROBE,  8),  DS(MV_STILL,    HD_WIDE,    LD_PULSE,   4),
  DS(MV_WIGGLE_S, HD_COUNTER, LD_RAINBOW,12),  DS(MV_STILL,    HD_CENTER,  LD_NEXT,    2),
  // 3) دوران (13 ث): يدور وينظر حوله ، «يدوخ» ، يتعرّج ، دوران سريع
  DS(MV_SPIN_R,   HD_LOOK,    LD_RAINBOW,10),  DS(MV_STILL,    HD_SHAKE,   LD_STROBE,  3),
  DS(MV_SPIN_L,   HD_LOOK,    LD_RAINBOW,10),  DS(MV_STILL,    HD_SHAKE,   LD_STROBE,  3),
  DS(MV_ZIG_F,    HD_SWING,   LD_NEXT,    8),  DS(MV_ZIG_B,    HD_SWING,   LD_NEXT,    8),
  DS(MV_FAST_R,   HD_FAR_L,   LD_RAINBOW, 4),  DS(MV_FAST_L,   HD_FAR_R,   LD_RAINBOW, 4),
  DS(MV_STILL,    HD_CENTER,  LD_PULSE,   2),
  // 4) غُمّيضة (10 ث): يختبئ (ينظر بعيدًا والضوء مطفأ) ثم «بخ!» ، يتسلل للخلف ويعود ، «وجدتك!»
  DS(MV_STILL,    HD_FAR_R,   LD_DIM,     4),  DS(MV_STILL,    HD_CENTER,  LD_WHITE,   2),
  DS(MV_STILL,    HD_FAR_L,   LD_DIM,     4),  DS(MV_STILL,    HD_CENTER,  LD_WHITE,   2),
  DS(MV_CREEP_B,  HD_SWEEP_L, LD_DIM,     6),  DS(MV_STILL,    HD_PEEK_R,  LD_PULSE,   4),
  DS(MV_CREEP_F,  HD_SWEEP_R, LD_RAINBOW, 6),  DS(MV_WIGGLE,   HD_COUNTER, LD_STROBE,  8),
  DS(MV_STILL,    HD_PEEK_L,  LD_NEXT,    4),
  // 5) حفلة (17 ث): كل شيء معًا ، وينتهي بوقفة
  DS(MV_WIGGLE,   HD_COUNTER, LD_FLASH,   8),  DS(MV_FAST_R,   HD_LOOK,    LD_RAINBOW, 6),
  DS(MV_FAST_L,   HD_LOOK,    LD_RAINBOW, 6),  DS(MV_SHIMMY,   HD_SHAKE,   LD_STROBE,  8),
  DS(MV_ZIG_F,    HD_SWING,   LD_NEXT,    6),  DS(MV_ZIG_B,    HD_SWING,   LD_NEXT,    6),
  DS(MV_WIGGLE_S, HD_SHAKE,   LD_FLASH,   8),  DS(MV_SPIN_R,   HD_WIDE,    LD_RAINBOW, 8),
  DS(MV_SPIN_L,   HD_WIDE,    LD_RAINBOW, 8),  DS(MV_STILL,    HD_CENTER,  LD_WHITE,   4),
};
// بداية كل مقطع داخل الجدول بالخطوات (المقطع r يمتد من BOUNDS[r-1] إلى BOUNDS[r])
static const uint8_t DR_BOUNDS[] PROGMEM = {0, 7, 13, 22, 31, 41};
#define DANCE_ROUTINES 5
static_assert(sizeof(DANCE) == 2 * 41, "DR_BOUNDS لا يطابق جدول الرقص");

// زوايا البحث في وضع المتابعة (الأصغر = يمين)
static const uint8_t SEARCH_ANGLES[] PROGMEM = {50, 130, 20, 160};
#define SEARCH_COUNT 4

// حالات الأوضاع الذاتية
enum { OB_ENTER = 0, OB_CRUISE, OB_BRAKE, OB_SCAN_R, OB_SCAN_L, OB_DECIDE, OB_BACKUP, OB_TURN, OB_RECENTER };
enum { FL_ENTER = 0, FL_TRACK, FL_SEARCH, FL_TURN, FL_RECENTER };

static void copyH(char *dst, const char *src) {
  uint8_t i = 0;
  if (src) {
    for (; i < H_MAX && src[i]; i++) dst[i] = src[i];
  }
  dst[i] = 0;
}

// ───────────────────────── التهيئة والحلقة ─────────────────────────
void Modes::begin() {
  mode_ = MODE_STANDBY;
  sub_ = 0;
  man_.kind = MK_NONE;
  taskKind_ = TK_NONE;
  taskH_[0] = 0;
  ledH_[0] = 0;
  ledReply_ = false;
  scan_.on = false;
  leds.setMode(MODE_STANDBY);
}

void Modes::update(uint32_t now) {
  // انتهاء مهلة لون LED القادم من التطبيق
  if (leds.takeManualExpired() && ledReply_) {
    ledReply_ = false;
    protocol.ok(ledH_);
  }

  if (scan_.on) scanStep_(now);
  if (cal_.st) calStep_(now);

  switch (mode_) {
    case MODE_MANUAL:   manualStep_(now);   break;
    case MODE_LINE:     lineStep_(now);     break;
    case MODE_OBSTACLE: obstacleStep_(now); break;
    case MODE_FOLLOW:   followStep_(now);   break;
    case MODE_DANCE:    danceStep_(now);    break;
    default: break;
  }

  // في الوضع اليدوي: بعد فترة سكون يعود المؤشر لنمط الخمول (دون مسح لون التطبيق)
  if (mode_ == MODE_MANUAL) {
    bool idle = motors.idle() && (uint32_t)(now - motors.lastActiveMs()) > IDLE_TO_STANDBY_MS;
    if (idle != ledIdle_) {
      ledIdle_ = idle;
      leds.setBase(idle ? MODE_STANDBY : MODE_MANUAL);
    }
  }
}

// ───────────────────────── تبديل الأوضاع ─────────────────────────
void Modes::enterMode_(uint8_t m, uint8_t arg) {
  cancelScan_();
  if (cal_.st) calEnd_(ERR_CANCELLED, 0);
  chassis.halt();                         // يلغي أي لفّ جارٍ (ويستدعي cbTask/cbMode) ويوقف المحركات
  man_.kind = MK_NONE;

  mode_ = m;
  sub_ = 0;
  subSince_ = millis();
  ledIdle_ = false;
  lineLast_ = 0;
  lostSince_ = 0;
  lostAt_ = 0;
  tgt_ = 0;
  searches_ = 0;
  turnDone_ = false;
  dStarted_ = false;
  danceId_ = arg;
  dRoutine_ = arg ? arg : 1;
  dT0_ = dNext_ = subSince_;              // الرقصة تبدأ في أول دورة (وزمنها k صفر حتى ذلك الحين)
  dL_ = dR_ = 0;
  leds.setMode(m);

  switch (m) {
    case MODE_LINE:
    case MODE_DANCE:
      head.pan(90);
      break;
    case MODE_OBSTACLE:
    case MODE_FOLLOW:
      probe.start(90);                    // الحالة 0 = ENTER: ننتظر استقرار الرأس وأول قياسات
      break;
    default:
      break;
  }
}

uint8_t Modes::setMode(uint8_t m, uint8_t arg) {
  if (m >= MODE_COUNT) return ERR_ARG;
  if (m == MODE_DANCE && arg > DANCE_ROUTINES) return ERR_ARG;
  if ((m == MODE_OBSTACLE || m == MODE_FOLLOW) && !sonar.ok()) {
    leds.flash(255, 0, 0, 300);
    return ERR_UNAVAILABLE;
  }
  if (m == MODE_STANDBY) {
    stopAll();
    return 0;
  }
  enterMode_(m, arg);
  return 0;
}

void Modes::stopAll() {
  enterMode_(MODE_STANDBY, 0);
  if (taskKind_ != TK_NONE) endTask_(ERR_CANCELLED);
}

// انقطع الهاتف (N101): القيادة اليدوية والمهام (لفّ ، مسح ، قياس) تتوقف فورًا ؛ الأوضاع الذاتية تكمل عملها
void Modes::linkLost() {
  if (mode_ != MODE_MANUAL && mode_ != MODE_STANDBY) return;
  cancelScan_();
  if (cal_.st) calEnd_(ERR_CANCELLED, 0);
  if (chassis.turning()) chassis.cancelTurn();            // يستدعي cbTask فيُرسل {H_err5}
  man_.kind = MK_NONE;
  chassis.stop();
}

// ───────────────────────── المهام وردودها ─────────────────────────
void Modes::beginTask_(uint8_t kind, const char *h) {
  if (taskKind_ != TK_NONE) endTask_(ERR_CANCELLED);
  taskKind_ = kind;
  copyH(taskH_, h);
}

void Modes::endTask_(uint8_t err) {
  taskKind_ = TK_NONE;
  if (taskH_[0]) protocol.done(taskH_, err);
  taskH_[0] = 0;
}

void Modes::ledTimedReply(const char *h) {
  copyH(ledH_, h);
  ledReply_ = (ledH_[0] != 0);
}

void Modes::cbTask(uint8_t code) {
  if (modes.taskKind_ != TK_TURN) return;
  uint8_t e = (code == 1) ? ERR_NONE : (code == 3 ? ERR_TIMEOUT : ERR_CANCELLED);
  modes.endTask_(e);
}

void Modes::cbMode(uint8_t code) {
  modes.turnDone_ = true;
  modes.turnCode_ = code;
}

// ───────────────────────── الوضع اليدوي ─────────────────────────
// أي أمر قيادة حقيقي (غير صفري) يستولي على الروبوت ويلغي المهام والأوضاع الذاتية.
void Modes::prepManual_() {
  cancelScan_();
  if (cal_.st) calEnd_(ERR_CANCELLED, 0);                // يُرسل {H_err5} لمهمة القياس
  if (chassis.turning()) chassis.cancelTurn();            // يستدعي cbTask فيُرسل {H_err5}
  if (mode_ != MODE_MANUAL) enterMode_(MODE_MANUAL, 0);
}

void Modes::drive(int16_t thr, int16_t steer, uint16_t ttlMs) {
  bool zero = (thr == 0 && steer == 0);
  if (zero) {
    // إفلات الجويستيك: لا يلغي وضعًا ذاتيًا ولا مهمة جارية (لفّ/قياس) ؛ يوقف الحركة اليدوية فقط
    if (mode_ != MODE_MANUAL || chassis.turning() || cal_.st) return;
    man_.kind = MK_NONE;
    chassis.stop();
    return;
  }
  prepManual_();
  man_.kind = MK_DRIVE;
  man_.a = (int16_t)rclamp(thr, -255, 255);
  man_.b = (int16_t)rclamp(steer, -255, 255);
  man_.expireAt = ttlMs ? millis() + ttlMs : 0;
}

void Modes::manualStep_(uint32_t now) {
  if (man_.kind == MK_NONE) return;
  if (man_.expireAt && (int32_t)(now - man_.expireAt) >= 0) {   // انتهت مهلة الأمان: لم يتجدّد الأمر
    man_.kind = MK_NONE;
    chassis.stop();
    return;
  }
  chassis.drive(man_.a, man_.b);
}

// ───────────────────────── لفّ بزاوية ─────────────────────────
uint8_t Modes::turn(int16_t deg, uint8_t speed, uint16_t timeoutMs, const char *h) {
  if (deg < -720 || deg > 720) return ERR_ARG;
  if (chassis.turning() || scan_.on || cal_.st) return ERR_BUSY;
  if (mode_ != MODE_MANUAL && mode_ != MODE_STANDBY) return ERR_BUSY;
  prepManual_();                                          // يحوّل إلى MANUAL ويوقف أي حركة سابقة
  man_.kind = MK_NONE;
  beginTask_(TK_TURN, h);
  chassis.turnBy(deg, speed, timeoutMs, cbTask);          // deg=0 ينتهي فورًا عبر cbTask
  return 0;
}

// ───────────────────────── مسح راداري ─────────────────────────
uint8_t Modes::scan(int16_t from, int16_t to, uint8_t step, const char *h) {
  if (!sonar.ok()) return ERR_UNAVAILABLE;
  if (scan_.on || chassis.turning() || cal_.st) return ERR_BUSY;
  if (mode_ != MODE_MANUAL && mode_ != MODE_STANDBY) return ERR_BUSY;
  if (!motors.idle()) return ERR_BUSY;                    // الحارس معطّل والرأس جانبي: لا نتحرك أثناء المسح
  if (step == 0) step = SCAN_STEP_DEFAULT;
  if (step < 5) step = 5;
  if (step > 60) step = 60;
  from = (int16_t)rclamp(from, PAN_MIN, PAN_MAX);
  to   = (int16_t)rclamp(to,   PAN_MIN, PAN_MAX);
  int16_t span = from > to ? from - to : to - from;
  if ((uint16_t)(span / step) + 1 > SCAN_MAX_POINTS) return ERR_ARG;

  beginTask_(TK_SCAN, h);
  scan_.on = true;
  scan_.cur = from;
  scan_.to = to;
  scan_.step = (to >= from) ? (int16_t)step : -(int16_t)step;
  probe.start(from);
  return 0;
}

void Modes::scanStep_(uint32_t now) {
  if (!probe.update(now)) return;
  protocol.scanPoint(scan_.cur, probe.ok ? probe.cm : 0);

  if (scan_.cur == scan_.to) {                            // آخر نقطة
    scan_.on = false;
    head.pan(90);
    if (taskKind_ == TK_SCAN) endTask_(ERR_NONE);
    return;
  }
  int16_t next = scan_.cur + scan_.step;
  if ((scan_.step > 0 && next > scan_.to) || (scan_.step < 0 && next < scan_.to)) next = scan_.to;
  scan_.cur = next;
  probe.start(next);
}

void Modes::cancelScan_() {
  if (!scan_.on) return;
  scan_.on = false;
  probe.st = 0;
  head.pan(90);
  if (taskKind_ == TK_SCAN) endTask_(ERR_CANCELLED);
}

// ───────────────────────── قياس السرعة القصوى بالسونار ─────────────────────────
// السيارة واقفة أمام جدار (1 إلى 1.9 م). تسير مستقيمة بأقصى قدرة ، وبعد أن تستقر سرعتها نحسب ميل المسافة
// مع الزمن بانحدار خطي على قياسات السونار. السرعة ← «السرعة القصوى» بنموذج المحرك نفسه (منطقة الخمول وجهد
// البطارية) ثم تُحفظ في المعامل 16. الأمان: تكبح وحدها حين تقترب من الجدار بمسافة تكفي سرعتها المقيسة.
uint8_t Modes::calibrate(const char *h) {
  if (!sonar.ok()) return ERR_UNAVAILABLE;
  if (cal_.st || scan_.on || chassis.turning()) return ERR_BUSY;
  if (mode_ != MODE_MANUAL && mode_ != MODE_STANDBY) return ERR_BUSY;
  if (!motors.idle()) return ERR_BUSY;                    // يبدأ القياس والسيارة واقفة
  prepManual_();
  man_.kind = MK_NONE;
  beginTask_(TK_CAL, h);
  cal_.st = 1;
  probe.start(90);                                        // الرأس للأمام ، ثم مسافة موثوقة
  return 0;
}

void Modes::calEnd_(uint8_t err, int16_t top) {
  bool moving = cal_.st >= 2;
  cal_.st = 0;
  probe.st = 0;
  chassis.guardOff = false;
  if (moving) chassis.halt();                             // كبح فوري
  paramsApply();                                          // يعيد سقف السرعة وأزمنة التسارع المضبوطة
  if (err) { endTask_(err); return; }
  paramSet(16, top);                                      // يُطبَّق ويُحفظ في EEPROM
  taskKind_ = TK_NONE;
  protocol.num(taskH_, P.topSpeedCms);
  taskH_[0] = 0;
}

__attribute__((noinline)) void Modes::calStep_(uint32_t now32) {
  // الوصول إلى الحالة عبر مؤشر في سجلّ (ldd/std) بدل العناوين الثابتة (lds/sts): أصغر بكثير في الفلاش
  auto *c = &cal_;
  asm("" : "+b"(c));
  const uint16_t now = (uint16_t)now32;
  if (c->st == 1) {
    if (!probe.update(now32)) return;
    if (!probe.ok) { calEnd_(ERR_UNAVAILABLE, 0); return; }
    if (probe.cm < CAL_MIN_CM || probe.cm > CAL_MAX_CM) { calEnd_(ERR_SPACE, 0); return; }
    c->st = 2;
    c->t0 = now;
    c->k = 0;
    c->seq = sonar.seq();
    motors.setTimes(CAL_LAUNCH_MS, P.stopMs, P.turnMs);       // إقلاع قصير ثابت مهما كان المعامل 18: تبقى مسافة أطول للقياس
    chassis.guardOff = true;                                  // قاعدة التوقف أدناه تحمي السيارة (تعمل حتى والحارس مطفأ)
    return;
  }

  // ── السير (2 الإقلاع والاستقرار ، 3 نافذة القياس) ──
  // السونار توقف عن القياس (سلك مفكوك مثلًا): لا نسير معصوبي العينين أكثر من ربع ثانية
  if (!sonar.ok() || (uint16_t)(now - (c->k ? c->tLast : c->t0)) > CAL_BLIND_MS) { calEnd_(ERR_UNAVAILABLE, 0); return; }
  if ((uint16_t)(now - c->t0) > CAL_TIMEOUT_MS) { calEnd_(ERR_TIMEOUT, 0); return; }
  motors.setMaxSpeed(255);                                // أقصى قدرة مهما كان المعامل 1
  chassis.drive(255, 0);                                  // مستقيم بتثبيت الاتجاه بالجيرو

  if (sonar.seq() == c->seq) return;                      // لا قياس جديد
  c->seq = sonar.seq();
  // المرشّح يقبل القياس فورًا ⇒ المسافة تخص لحظة إطلاق هذا القياس نفسه
  int16_t d = (int16_t)sonar.cm();
  uint16_t t = (uint16_t)sonar.sampleMs();
  c->tLast = t;
  if (c->k < 3) c->k++;
  if (c->k < 2) return;
  if (d >= SONAR_FAR_CM) { calEnd_(ERR_MEASURE, 0); return; }   // فقدنا الجدار

  // السرعة الآن (للأمان): الأكبر بين التقدير وتغيّر المسافة في آخر قياسين
  int16_t v = motors.speedCms();
  if (c->k >= 3) {
    int16_t dt = (int16_t)(t - c->tP2);
    if (dt > 0) {
      int16_t vr = (int16_t)((int32_t)(c->dP2 - d) * 1000L / dt);
      if (vr > v) v = vr;
    }
  }
  c->tP2 = c->tP1; c->dP2 = c->dP1;
  c->tP1 = t;      c->dP1 = d;
  if (v < 0) v = 0;
  if (v > 360) v = 360;
  int16_t h = v / 2;
  bool stop = d <= (int16_t)(P.guardStopCm + CAL_MARGIN_CM + v * 3 / 20 + (uint16_t)(h * h) / (CAL_DECEL / 2));

  if (c->st == 2) {
    if (stop) { calEnd_(ERR_SPACE, 0); return; }          // اقتربنا قبل أن تستقر السرعة: المسافة لا تكفي
    if ((uint16_t)(now - c->t0) < (P.ramp ? CAL_LAUNCH_MS : 0) + CAL_SETTLE_MS) return;       // الإقلاع ثم الاستقرار
    c->st = 3;
    c->tw = t;
    c->n = 0;
    memset(&c->sTT, 0, 3 * sizeof(uint32_t) + 3 * sizeof(uint16_t));
  }

  // نافذة القياس: تنتهي بانقضاء مدتها أو بالاقتراب من الجدار. نجمع معها القدرة الفعلية (تصحيح الاتجاه يغيّرها قليلًا)
  uint16_t x = (uint16_t)(t - c->tw);
  if (x > 1000) x = 1000;
  uint8_t dd = (uint8_t)d;
  c->n++;
  c->sT += x;
  c->sD += dd;
  c->sTT += (uint32_t)x * x;
  c->sTD += (uint32_t)x * dd;
  c->sDD += (uint16_t)(dd * dd);
  c->sPwm += (uint16_t)((motors.left() + motors.right()) / 2);
  if (!stop && x < CAL_WINDOW_MS) return;
  calSolve_(stop);
}

// الانحدار الخطي على نافذة القياس ← السرعة ← «السرعة القصوى» (المعامل 16)
__attribute__((noinline)) void Modes::calSolve_(bool nearWall) {
  auto *c = &cal_;
  asm("" : "+b"(c));
  int32_t n = c->n;
  if (n < CAL_MIN_SAMPLES) { calEnd_(nearWall ? ERR_SPACE : ERR_MEASURE, 0); return; }
  int32_t sxx = (int32_t)(n * c->sTT - (uint32_t)c->sT * c->sT);   // n² × تباين الزمن
  int32_t sxy = (int32_t)(n * c->sTD - (uint32_t)c->sT * c->sD);   // سالب: المسافة تتناقص
  int32_t syy = (int32_t)(n * c->sDD - (uint32_t)c->sD * c->sD);
  if (sxx < 100 || syy <= 0) { calEnd_(ERR_MEASURE, 0); return; }
  int32_t vm = -(sxy * 10) / (sxx / 100);                 // الميل (سم/مللي ثانية) × 1000 = السرعة سم/ث
  int32_t pa = c->sPwm - (int32_t)MOTOR_DEADBAND_PWM * n; // n × (متوسط القدرة − الخمول)
  // سرعة معقولة (10 سم/ث إلى 4 م/ث) ، وجودة الخط المستقيم (R² ≥ 0.9): القياسات تتناقص بانتظام ولا يشوبها صدى خاطئ
  if (vm < 10 || vm > 400 || pa < 20 * n ||
      (float)sxy * (float)sxy < 0.9f * (float)sxx * (float)syy) { calEnd_(ERR_MEASURE, 0); return; }
  // نموذج المحرك: v = (pwm − الخمول) × السرعة القصوى × تصحيح البطارية ÷ (255 − الخمول) ÷ 256
  int32_t den = pa * motors.battK();
  calEnd_(ERR_NONE, (int16_t)((vm * (255 - MOTOR_DEADBAND_PWM) * 256L * n + den / 2) / den));
}

// ───────────────────────── تتبّع الخط ─────────────────────────
void Modes::lineStep_(uint32_t now) {
  if (sensors.lifted()) {                                 // مرفوعة عن الأرض: توقف حتى توضع
    chassis.stop();
    lostSince_ = 0;
    return;
  }
  bool L = sensors.lineL(), M = sensors.lineM(), R = sensors.lineR();
  int16_t v = P.lineSpeed;
  int16_t inner = (int16_t)((int32_t)v * LINE_INNER_PCT / 100);

  if (L || M || R) {
    lostSince_ = 0;
    if (M) {
      if (L && !R)      { chassis.wheels(v / 2, v); lineLast_ = -1; }   // الخط ينحرف يسارًا: انعطاف ناعم
      else if (R && !L) { chassis.wheels(v, v / 2); lineLast_ = +1; }   // ويمينًا
      else              { chassis.wheels(v, v); }
    } else if (R && !L) { chassis.wheels(v, inner); lineLast_ = +1; }   // الخط عند اليمين فقط: انعطف يمينًا
    else if (L && !R)   { chassis.wheels(inner, v); lineLast_ = -1; }
    else                { chassis.wheels(v, v); }                       // L و R معًا: تقاطع أو خط عريض
    return;
  }

  // ضاع الخط: توقف قصير، ثم بحث نحو آخر جهة رأينا الخط فيها، ثم الجهة الأخرى، ثم توقف
  if (lostSince_ == 0) lostSince_ = now;
  uint32_t t = now - lostSince_;
  int8_t first = lineLast_ ? lineLast_ : 1;
  if (t < LINE_LOST_STOP_MS) {
    chassis.stop();
  } else if (t < (uint32_t)LINE_LOST_STOP_MS + LINE_SEARCH_FIRST) {
    chassis.wheels(first * v, -first * v);
  } else if (t < LINE_SEARCH_TOTAL) {
    chassis.wheels(-first * v, first * v);
  } else {
    chassis.stop();
    if ((uint32_t)(now - faultMs_) > 1500) {              // تنبيه أحمر كل 1.5 ث حتى نرى الخط
      faultMs_ = now;
      leds.flash(255, 0, 0, 150);
    }
  }
}

// ───────────────────────── تجنّب العوائق ─────────────────────────
void Modes::sonarFault_(uint32_t now) {
  chassis.stop();
  if ((uint32_t)(now - faultMs_) > 1500) {
    faultMs_ = now;
    leds.flash(255, 0, 0, 200);
  }
}

void Modes::obstacleStep_(uint32_t now) {
  if (sensors.lifted()) {                                 // مرفوعة: ألغِ أي لفّ وتوقف ثم أعد التمركز عند وضعها
    chassis.cancelTurn();
    chassis.stop();
    if (sub_ != OB_ENTER && sub_ != OB_RECENTER) {
      probe.start(90);
      sub_ = OB_RECENTER;
    }
    return;
  }

  switch (sub_) {
    case OB_ENTER:
    case OB_RECENTER:
      if (probe.update(now)) sub_ = OB_CRUISE;
      break;

    case OB_CRUISE: {
      if (!sonar.ok()) { sonarFault_(now); break; }
      chassis.drive(P.autoSpeed, 0);                       // تثبيت الاتجاه بالجيرو أثناء الانطلاق
      bool near = sonar.valid(now, 250) && head.panSettled(now) && sonar.cm() <= P.obstacleCm;
      if (near || chassis.guardBlocking()) {
        chassis.stop();
        subSince_ = now;
        sub_ = OB_BRAKE;
      }
      break;
    }

    case OB_BRAKE:
      if ((uint32_t)(now - subSince_) >= OBST_BRAKE_MS) {  // انتظر توقف السيارة تمامًا قبل مسح الجانبين
        probe.start(SCAN_RIGHT_DEG);
        sub_ = OB_SCAN_R;
      }
      break;

    case OB_SCAN_R:
      if (probe.update(now)) {
        distR_ = probe.cm;
        probe.start(SCAN_LEFT_DEG);
        sub_ = OB_SCAN_L;
      }
      break;

    case OB_SCAN_L:
      if (probe.update(now)) {
        distL_ = probe.cm;
        head.pan(90);                                      // أعد الرأس للأمام أثناء اتخاذ القرار
        sub_ = OB_DECIDE;
      }
      break;

    case OB_DECIDE: {
      uint16_t clearCm = (uint16_t)P.obstacleCm + OBST_CLEAR_EXTRA;
      dir_ = (distR_ >= distL_) ? 1 : -1;                  // + يمين ، - يسار : نحو الجهة الأوسع
      uint16_t best = distR_ > distL_ ? distR_ : distL_;
      turnDone_ = false;
      if (best >= clearCm) {
        chassis.turnBy(dir_ * OBST_TURN_DEG, 150, 3500, cbMode);
        sub_ = OB_TURN;
      } else {                                             // الجهتان مسدودتان: ارجع للخلف ثم لفّ كبير
        subSince_ = now;
        sub_ = OB_BACKUP;
      }
      break;
    }

    case OB_BACKUP:
      chassis.drive(-(int16_t)P.autoSpeed, 0);
      if ((uint32_t)(now - subSince_) >= OBST_BACK_MS) {
        chassis.stop();
        turnDone_ = false;
        chassis.turnBy(dir_ * OBST_TURN_BACK_DEG, 150, 4000, cbMode);
        sub_ = OB_TURN;
      }
      break;

    case OB_TURN:
      if (turnDone_) {
        turnDone_ = false;
        probe.start(90);
        sub_ = OB_RECENTER;
      }
      break;

    default:
      sub_ = OB_ENTER;
      probe.start(90);
      break;
  }
}

// ───────────────────────── متابعة جسم ─────────────────────────
void Modes::followStep_(uint32_t now) {
  if (sensors.lifted()) {
    chassis.cancelTurn();
    chassis.stop();
    if (sub_ != FL_ENTER && sub_ != FL_RECENTER) {
      probe.start(90);
      sub_ = FL_RECENTER;
    }
    return;
  }

  switch (sub_) {
    case FL_ENTER:
    case FL_RECENTER:
      if (probe.update(now)) {
        lostAt_ = 0;
        sub_ = FL_TRACK;
      }
      break;

    case FL_TRACK: {
      if (!sonar.ok()) { sonarFault_(now); break; }
      if (!(sonar.valid(now, 300) && head.panSettled(now))) break;
      uint16_t d = sonar.cm();
      // نتبع هدفًا معروفًا ما دام لم يقفز بعيدًا (اليد لا تبتعد 20 سم في 35ms ؛ القفزة تعني أننا نرى ما خلفها) ،
      // وبلا هدف لا نمسك إلا شيئًا يقترب أمامنا (يدًا) — لا الخزانة البعيدة
      bool hit = tgt_ ? (d <= FOLLOW_RANGE_CM && d <= tgt_ + FOLLOW_JUMP_CM) : (d <= FOLLOW_ACQUIRE_CM);
      if (hit) {                                           // هدف أمامنا: حافظ على مسافة ثابتة
        tgt_ = d;
        lostAt_ = 0;
        searches_ = 0;
        int16_t err = (int16_t)d - FOLLOW_TARGET_CM;
        if (err > FOLLOW_BAND_CM) {
          int16_t v = FOLLOW_MIN_PWM + FOLLOW_KP * (err - FOLLOW_BAND_CM);
          if (v > P.autoSpeed) v = P.autoSpeed;
          chassis.drive(v, 0);
        } else if (err < -FOLLOW_BAND_CM) {
          int16_t v = FOLLOW_MIN_PWM + FOLLOW_KP * (-err - FOLLOW_BAND_CM);
          if (v > 120) v = 120;
          chassis.drive(-v, 0);
        } else {
          chassis.stop();
        }
      } else {                                             // فقدنا الهدف: توقف ، وبعد لحظة ابحث عنه بالرأس
        chassis.stop();
        if (!tgt_) break;                                  // بلا هدف أصلًا: ننتظر يدًا تقترب أمامنا
        if (lostAt_ == 0) lostAt_ = now;
        if ((uint32_t)(now - lostAt_) >= FOLLOW_LOST_MS) {
          sIdx_ = 0;
          bestCm_ = 0xFFFF;
          probe.start(pgm_read_byte(&SEARCH_ANGLES[0]));
          sub_ = FL_SEARCH;
        }
      }
      break;
    }

    case FL_SEARCH:
      if (probe.update(now)) {
        if (probe.ok && probe.cm < bestCm_) { bestCm_ = probe.cm; bestA_ = pgm_read_byte(&SEARCH_ANGLES[sIdx_]); }
        if (++sIdx_ < SEARCH_COUNT) { probe.start(pgm_read_byte(&SEARCH_ANGLES[sIdx_])); break; }
        // نظرنا في كل الاتجاهات: أقرب شيء ، إن كان قريبًا كاليد ، نستدير نحوه ونكمل المتابعة
        if (bestCm_ <= FOLLOW_RANGE_CM && bestCm_ <= tgt_ + FOLLOW_JUMP_CM + 10) {
          tgt_ = bestCm_;
          turnDone_ = false;
          chassis.turnBy(90 - (int16_t)bestA_, 150, 3000, cbMode);   // زاوية الرأس < 90 = يمين ⇒ لفّ موجب
          sub_ = FL_TURN;
        } else {                                           // لم نجدها: نعيد البحث ، وبعد عدة دورات ننتظر يدًا جديدة
          if (++searches_ >= FOLLOW_SEARCHES) tgt_ = 0;
          lostAt_ = 0;
          probe.start(90);
          sub_ = FL_RECENTER;
        }
      }
      break;

    case FL_TURN:
      if (turnDone_) {
        turnDone_ = false;
        probe.start(90);
        sub_ = FL_RECENTER;
      }
      break;

    default:
      sub_ = FL_ENTER;
      probe.start(90);
      break;
  }
}

// ───────────────────────── رقص ─────────────────────────
static inline uint8_t routineStart(uint8_t r) { return pgm_read_byte(&DR_BOUNDS[r - 1]); }
static inline uint8_t routineEnd(uint8_t r)   { return pgm_read_byte(&DR_BOUNDS[r]); }

void Modes::danceStep_(uint32_t now) {
  if ((int32_t)(now - dNext_) >= 0) {                     // حانت النقرة التالية (شبكة ثابتة كل 125ms بلا انجراف)
    if (!dStarted_) {
      dStarted_ = true;
      dT0_ = dNext_ = now;
      dQ_ = 0;
      dRoutine_ = danceId_ ? danceId_ : 1;
      dStep_ = routineStart(dRoutine_);
      danceLoad_();
    } else {
      dQ_++;
      if (++dU_ >= dN_) danceLoad_();                     // انتهت الخطوة
    }
    dNext_ += DANCE_TICK_MS;
    danceTick_();
  }
  // أعد تطبيق سرعة الخطوة كل دورة (ليعمل الحارس أثناء التقدّم) ، وتوقف إن رُفعت السيارة
  if (sensors.lifted()) chassis.stop();
  else                  chassis.wheels(dL_, dR_);
}

// الخطوة التالية من الجدول (وعند نهاية المقطع: التالي ، أو إعادة المقطع المختار)
void Modes::danceLoad_() {
  if (dStep_ >= routineEnd(dRoutine_)) {
    if (!danceId_) dRoutine_ = (dRoutine_ >= DANCE_ROUTINES) ? 1 : dRoutine_ + 1;
    dStep_ = routineStart(dRoutine_);
  }
  uint8_t a = pgm_read_byte(&DANCE[2 * dStep_]), b = pgm_read_byte(&DANCE[2 * dStep_ + 1]);
  dStep_++;
  dMv_ = a >> 4;
  dHd_ = a & 15;
  dLd_ = b >> 5;
  dN_ = (uint8_t)(((b & 31) + 1) * 2);
  dU_ = 0;
  if (dLd_ == LD_NEXT) dHue_ += 85;                       // لون جديد مع كل خطوة من هذا النوع
}

// كل نقرة: العجلتان والرأس والضوء حسب أنماط الخطوة ومكاننا من الإيقاع
void Modes::danceTick_() {
  const uint8_t ph = (dQ_ >> 1) & 1;                      // يتبدّل كل نصف نبضة (250ms)
  int8_t l = (int8_t)pgm_read_byte(&MOVES[dMv_][0]);
  int8_t r = (int8_t)pgm_read_byte(&MOVES[dMv_][1]);
  uint8_t alt = pgm_read_byte(&MOVES[dMv_][2]);
  if (ph && alt == 1) { l = -l; r = -r; }
  else if (ph && alt == 2) { int8_t t = l; l = r; r = t; }
  dL_ = (int16_t)l * DANCE_SPEED / 100;
  dR_ = (int16_t)r * DANCE_SPEED / 100;

  uint8_t a = 0;
  switch (dHd_) {
    case HD_CENTER:  a = 90; break;
    case HD_RIGHT:   a = 50; break;
    case HD_LEFT:    a = 130; break;
    case HD_SWING:   a = ph ? 60 : 120; break;                      // يلتفت يمينًا ويسارًا مع الإيقاع
    case HD_SHAKE:   a = (dQ_ & 1) ? 76 : 104; break;              // «لا لا لا» سريعة
    case HD_SWEEP_L: a = (uint8_t)(25 + 130U * dU_ / (dN_ - 1)); break;
    case HD_SWEEP_R: a = (uint8_t)(155 - 130U * dU_ / (dN_ - 1)); break;
    case HD_COUNTER: a = ph ? 50 : 130; break;                     // عكس اهتزاز الجسم: كأنه يبقى ناظرًا إليك
    case HD_BOB:     a = ph ? 72 : 108; break;
    case HD_PEEK_R:  a = dU_ < dN_ / 2 ? 20 : 90; break;
    case HD_PEEK_L:  a = dU_ < dN_ / 2 ? 160 : 90; break;
    case HD_LOOK:    a = (uint8_t)(30 + (uint8_t)((dQ_ >> 1) * 37) % 121); break;   // ينظر حوله هنا وهناك
    case HD_FAR_R:   a = 15; break;
    case HD_FAR_L:   a = 165; break;
    case HD_WIDE:    a = (dQ_ & 4) ? 30 : 150; break;              // التفاتة واسعة كل نبضة
    default: break;                                                // HD_HOLD
  }
  if (a) head.pan(a);

  switch (dLd_) {
    case LD_RAINBOW: dHue_ += 13;                                   // ثم كالثابت
      // fallthrough
    case LD_KEEP:
    case LD_NEXT:    leds.setHue(dHue_); break;
    case LD_FLASH:   if (ph) leds.setRgb(0, 0, 0); else leds.setHue(dHue_); break;
    case LD_STROBE:  if (dQ_ & 1) leds.setRgb(0, 0, 0); else leds.setRgb(255, 255, 255); break;
    case LD_PULSE:   if (dQ_ & 2) leds.setRgb(0, 0, 0); else leds.setHue(dHue_); break;
    case LD_DIM:     leds.setRgb(0, 0, 0); break;
    default:         leds.setRgb(255, 255, 255); break;            // LD_WHITE
  }
}
