/*
 * map_core.h — خريطة الغرفة ومسار الروبوت أثناء وضع «تجنّب العوائق».
 *
 *  C++ صِرف مثل bridge_core.h: لا Arduino ولا ESP-IDF ، فيُختبر على الكمبيوتر. يُغذّى بإطارات حالة الأردوينو
 *  نفسها التي تمر بالجسر ({"m":..,"d":..,"v":..,"y":..,"p":..,"f":..,"a":..,"b":..}) ، فلا تعديل على الأردوينو.
 *
 *  الموضع (بلا مشفّرات عجلات): الاتجاه من الجيرو (y) ، والسرعة من خرج المحركات (a ، b) بالنموذج نفسه الذي
 *  يقدّر به الأردوينو سرعته (Motors::cms256_): منطقة خمول 40 ، والسرعة القصوى «topSpeedCms» (المعامل 16) ،
 *  وتصحيح جهد البطارية ، وتأخر القصور الذاتي 150/100 مللي ثانية. الخطأ يتراكم مع الوقت والانزلاق: الخريطة تقريبية.
 *  (في المحاكاة: نحو 10–25 سم بعد خمس دقائق إن كانت السرعة القصوى مضبوطة ، ونحو نصف متر إن أخطأت 15%.)
 *
 *  الخريطة: شبكة مربعات 5 سم (log-odds بقيمة int8 لكل مربع). كل قراءة سونار ثابتة الرأس ترسم خمسة أشعة داخل
 *  مخروط الحساس: ما قبل المسافة «فارغ» ونهايتها «عائق». ومسار الروبوت نفسه فارغ دائمًا.
 *  تُبنى فقط في الوضع 3 (تجنّب العوائق). تبدأ خريطة جديدة عند دخول الوضع أول مرة أو بعد رفع الروبوت عن الأرض.
 *
 *  الخيوط: feed() من حلقة loop ، و write()/clear() من خيط HTTP ؛ المستدعي يحمي الاستدعاءين بقفل واحد.
 */
#ifndef NASSAR_MAP_CORE_H
#define NASSAR_MAP_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

namespace nm {

static const uint8_t  CELL_CM        = 5;      // ضلع المربع
static const int16_t  SONAR_FWD_CM   = 8;      // الحساس على الرأس أمام مركز السيارة
static const uint16_t RANGE_MIN_CM   = 4;
static const uint16_t FAR_CM         = 200;    // SONAR_FAR_CM في الأردوينو: 200 تعني «لا شيء حتى 200 سم أو أبعد» (لا جدار)
static const uint16_t FAR_FREE_CM    = 150;    // مع «لا شيء»: نعدّ الفراغ حتى هنا فقط وبنصف الثقة (قد يكون سطحًا مائلًا لم يرجع صداه)
static const float    TURN_RATE_MAX  = 45.f;   // درجة/ث: أسرع من هذا لا نرسم (القراءة أقدم من الاتجاه الحالي)
static const uint8_t  FLAG_TURN      = 32;     // الأردوينو يدور إلى زاوية
static const uint16_t PATH_POINTS       = 1024;   // نقاط المسار المحفوظة (كل 5 سم) ≈ 50 م
static const uint32_t HEAD_SETTLE_MS = 300;    // السيرفو يحتاج هذا ليصل إلى زاويته: قبله القراءة من اتجاه آخر
static const uint8_t  MODE_OBSTACLE  = 3;
static const uint8_t  FLAG_LIFT      = 1;      // من حقل f في إطار الحالة
static const int      DEADBAND_PWM   = 40;     // MOTOR_DEADBAND_PWM في الأردوينو
static const float    BATT_NOMINAL_V = 7.4f;
static const float    TAU_UP_MS      = 150.f, TAU_DOWN_MS = 100.f;
static const uint8_t  FORMAT_VERSION = 1;
static const size_t   HEADER_BYTES   = 28;

// قيم المربع (log-odds) وحدودها
static const int8_t L_MIN = -100, L_MAX = 100;
static const int8_t FREE_BELOW = -10, MAYBE_ABOVE = 15, WALL_ABOVE = 40;

// ── قراءة إطار الحالة ──────────────────────────────────────────────
struct Tele {
  int32_t m = 0, d = 0, v = 0, y = 0, p = 90, f = 0, a = 0, b = 0;
};

// إطار حالة صالح = يبدأ بـ {" وكل مفاتيحه حرف واحد وقيمه أعداد صحيحة ، وفيه m و y و p و a و b على الأقل.
// الردود ({H_ok}) وإطار المعلومات ("H") ونقاط المسح ("A") ليست إطارات حالة.
inline bool parseTele(const char* s, size_t n, Tele& t) {
  if (n < 4 || s[0] != '{' || s[1] != '"' || s[n - 1] != '}') return false;
  unsigned seen = 0;
  size_t i = 1;
  while (i < n - 1) {
    if (s[i] != '"' || i + 4 >= n) return false;
    char k = s[i + 1];
    if (s[i + 2] != '"' || s[i + 3] != ':') return false;
    i += 4;
    bool neg = false;
    if (s[i] == '-') { neg = true; i++; }
    if (i >= n - 1 || s[i] < '0' || s[i] > '9') return false;
    int32_t v = 0;
    while (i < n - 1 && s[i] >= '0' && s[i] <= '9') { if (v < 100000000) v = v * 10 + (s[i] - '0'); i++; }
    if (neg) v = -v;
    switch (k) {
      case 'm': t.m = v; seen |= 1; break;
      case 'd': t.d = v; seen |= 2; break;
      case 'v': t.v = v; break;
      case 'y': t.y = v; seen |= 4; break;
      case 'p': t.p = v; seen |= 8; break;
      case 'f': t.f = v; break;
      case 'a': t.a = v; seen |= 16; break;
      case 'b': t.b = v; seen |= 32; break;
      case 'A': case 'H': case 'I': case 'B': return false;   // ليست حالة
      default: break;                                        // g ، h ، s ، k ، j … لا تلزمنا
    }
    if (s[i] == ',') i++;
    else if (i != n - 1) return false;
  }
  return (seen & (1 | 2 | 4 | 8 | 16 | 32)) == (1 | 2 | 4 | 8 | 16 | 32);
}

inline float wrap180(float a) {
  while (a > 180.f) a -= 360.f;
  while (a <= -180.f) a += 360.f;
  return a;
}

// سرعة السيارة (سم/ث) لخرج محركات أمامي pwm — نسخة من Motors::cms256_ في الأردوينو
inline float speedCms(float pwm, float topCms, float battV) {
  float a = pwm < 0 ? -pwm : pwm;
  if (a <= DEADBAND_PWM) return 0.f;
  float k = battV < 5.f ? 1.f : battV / BATT_NOMINAL_V;
  if (k < 205.f / 256.f) k = 205.f / 256.f;
  if (k > 307.f / 256.f) k = 307.f / 256.f;
  float v = (a - DEADBAND_PWM) * topCms * k / (255.f - DEADBAND_PWM);
  return pwm < 0 ? -v : v;
}

// ── الخريطة ─────────────────────────────────────────────────────────
class Mapper {
 public:
  // grid: side×side بايت يملكها المستدعي (في PSRAM على الـESP32) ؛ side زوجي
  void begin(int8_t* grid, uint16_t side) { g_ = grid; side_ = side; clear(); }
  void setTopSpeed(uint8_t cms) { if (cms >= 20 && cms <= 250) top_ = cms; }
  uint8_t topSpeed() const { return (uint8_t)top_; }
  uint32_t rev() const { return rev_; }
  bool active() const { return active_; }
  float x() const { return x_; }
  float y() const { return y_; }
  float heading() const { return th_; }
  uint16_t pathCount() const { return pathN_; }
  int8_t cellAt(int i, int j) const { return (g_ && inside(i, j)) ? g_[(size_t)j * side_ + i] : 0; }

  // خريطة جديدة فارغة ، والروبوت في المركز متجهًا إلى «الأعلى»
  void clear() {
    if (g_) memset(g_, 0, (size_t)side_ * side_);
    x_ = y_ = 0.f;
    th0_ = haveYaw_ ? yaw_ : 0.f;
    th_ = 0.f;
    pathN_ = pathHead_ = 0;
    lastPx_ = lastPy_ = 1e9f;
    i0_ = j0_ = 0xFFFF; i1_ = j1_ = 0;
    lost_ = false;
    rev_++;
  }

  // إطار من الأردوينو (أي إطار: غير الحالة يُتجاهل)
  void feed(const char* f, size_t n, uint32_t nowMs) {
    Tele t;
    if (!g_ || !parseTele(f, n, t)) return;
    step(t, nowMs);
  }

  void step(const Tele& t, uint32_t nowMs) {
    // (1) الاتجاه: الجيرو بعُشر الدرجة ملفوف ±180. قفزة كبيرة في إطار واحد = تصفير الجيرو ⇒ نبقي الاتجاه متصلًا
    float yaw = (float)t.y / 10.f;
    if (haveYaw_) {
      float dy = wrap180(yaw - yawRaw_);
      if (dy > 45.f || dy < -45.f) dy = 0.f;
      yaw_ += dy;
    } else {
      yaw_ = yaw;
      th0_ = yaw;
      haveYaw_ = true;
    }
    yawRaw_ = yaw;

    // (2) وضع التجنّب: خريطة جديدة أول مرة ، أو بعد إنزال الروبوت إن رُفع (وُضع في مكان آخر غالبًا)
    bool inObst = (t.m == MODE_OBSTACLE);
    bool lifted = (t.f & FLAG_LIFT) != 0;
    if (inObst && !lifted && (!started_ || lost_)) { clear(); started_ = true; }
    active_ = inObst;

    // (3) الموضع
    float thPrev = th_;
    th_ = yaw_ - th0_;
    uint32_t dtMs = lastMs_ ? (uint32_t)(nowMs - lastMs_) : 0;
    lastMs_ = nowMs ? nowMs : 1;
    if (dtMs > 1000) dtMs = 0;              // فجوة طويلة: لا نخمّن ما حدث فيها
    if (dtMs > 200) dtMs = 200;
    if (lifted) {
      lost_ = true;                          // عجلات تدور في الهواء: لا حركة ، والخريطة الحالية لم تعد مرتبطة بالموضع
      vEst_ = 0.f;
      dtMs = 0;
    }
    float vc = speedCms(0.5f * (float)(t.a + t.b), top_, (float)t.v / 100.f);
    if (dtMs) {
      float av = vc < 0 ? -vc : vc, ae = vEst_ < 0 ? -vEst_ : vEst_;
      float k = (float)dtMs / (av > ae ? TAU_UP_MS : TAU_DOWN_MS);
      if (k > 1.f) k = 1.f;
      vEst_ += (vc - vEst_) * k;
      float th = deg2rad(0.5f * (thPrev + th_));
      float ds = vEst_ * (float)dtMs / 1000.f;
      x_ += ds * sinf(th);
      y_ += ds * cosf(th);
    }
    // لا نصحّح المسافة بقراءة السونار: الحساس يرجع أقرب صدى في مخروطه كله ، فبجوار جدار موازٍ تبقى القراءة ثابتة
    // والسيارة تتحرك (جُرّب في المحاكاة فساءت الخريطة). أدقّ ما يحسّنها: قياس السرعة القصوى من الضبط (الأمر 24).
    bool settled = (t.p == lastP_) && (uint32_t)(nowMs - pSinceMs_) >= HEAD_SETTLE_MS;
    float dth = th_ - thPrev;
    bool spinning = (t.f & FLAG_TURN) != 0 || (dtMs && (dth < 0 ? -dth : dth) * 1000.f > TURN_RATE_MAX * (float)dtMs);

    // (4) الخريطة: في وضع التجنّب فقط
    bool changed = false;
    if (active_ && !lifted) {
      changed |= markRobot();
      changed |= addPath();
      if (t.d >= RANGE_MIN_CM && settled && !spinning) changed |= sonar((float)t.d, t.p);
    }
    if (t.p != lastP_) { lastP_ = t.p; pSinceMs_ = nowMs; }
    if (changed) rev_++;
  }

  // صورة الخريطة للتطبيق. since = آخر رقم وصله ؛ إن لم يتغير شيء تُرسل الترويسة والموضع فقط.
  //  [0]'N' [1]'M' [2]نسخة [3]أعلام(1 يبني الآن ، 2 رُفع ، 4 فيها شيء) [4..7]rev [8]سم/مربع [9]0
  //  [10..11]side [12..13]x سم [14..15]y سم [16..17]الاتجاه بعُشر الدرجة 0..3599 (موجب = يمين)
  //  [18..19]i0 [20..21]j0 [22..23]w [24..25]h [26..27]عدد نقاط المسار
  //  ثم نقاط المسار (x ، y سم int16) ، ثم w×h مربعًا بِبتّين: 0 مجهول 1 فارغ 2 عائق محتمل 3 عائق
  //  (صفًّا صفًّا من j0 صعودًا ، أربعة مربعات في البايت والأدنى أولًا). كل الأعداد little-endian.
  size_t write(uint8_t* o, size_t cap, uint32_t since) const {
    if (cap < HEADER_BYTES) return 0;
    bool full = (since != rev_) && (i1_ >= i0_) && (i0_ != 0xFFFF);
    uint16_t w = full ? (uint16_t)(i1_ - i0_ + 1) : 0, h = full ? (uint16_t)(j1_ - j0_ + 1) : 0;
    uint16_t np = (since != rev_) ? pathN_ : 0;
    size_t cells = ((size_t)w * h + 3) / 4;
    while (np && HEADER_BYTES + (size_t)np * 4 + cells > cap) np /= 2;   // ضاق المكان: مسار أقصر
    if (HEADER_BYTES + (size_t)np * 4 + cells > cap) { w = h = 0; cells = 0; }
    uint8_t fl = (active_ ? 1 : 0) | (lost_ ? 2 : 0) | ((i0_ != 0xFFFF) ? 4 : 0);
    float hd = th_; while (hd < 0) hd += 360.f; while (hd >= 360.f) hd -= 360.f;
    o[0] = 'N'; o[1] = 'M'; o[2] = FORMAT_VERSION; o[3] = fl;
    put32(o + 4, rev_); o[8] = CELL_CM; o[9] = 0;
    put16(o + 10, side_); put16(o + 12, (uint16_t)clamp16(x_)); put16(o + 14, (uint16_t)clamp16(y_));
    put16(o + 16, (uint16_t)((int)(hd * 10.f + 0.5f) % 3600));
    put16(o + 18, w ? i0_ : 0); put16(o + 20, w ? j0_ : 0); put16(o + 22, w); put16(o + 24, h); put16(o + 26, np);
    size_t k = HEADER_BYTES;
    // آخر np نقطة (الأحدث) بترتيبها الزمني
    for (uint16_t q = 0; q < np; q++) {
      uint16_t idx = (uint16_t)((pathHead_ + PATH_POINTS - np + q) % PATH_POINTS);
      put16(o + k, (uint16_t)px_[idx]); put16(o + k + 2, (uint16_t)py_[idx]); k += 4;
    }
    memset(o + k, 0, cells);
    size_t c = 0;
    for (uint16_t jj = 0; jj < h; jj++) {
      const int8_t* row = g_ + (size_t)(j0_ + jj) * side_ + i0_;
      for (uint16_t ii = 0; ii < w; ii++, c++) o[k + c / 4] |= (uint8_t)(code(row[ii]) << ((c % 4) * 2));
    }
    return k + cells;
  }

  // أقصى حجم لصورة الخريطة (لحجز ذاكرة الإرسال)
  static size_t maxBytes(uint16_t side) { return HEADER_BYTES + (size_t)PATH_POINTS * 4 + ((size_t)side * side + 3) / 4; }

  static uint8_t code(int8_t v) { return v <= FREE_BELOW ? 1 : v >= WALL_ABOVE ? 3 : v >= MAYBE_ABOVE ? 2 : 0; }

 private:
  static float deg2rad(float d) { return d * 0.017453292f; }
  static int16_t clamp16(float v) { return v > 32000.f ? 32000 : v < -32000.f ? -32000 : (int16_t)(v < 0 ? v - 0.5f : v + 0.5f); }
  static void put16(uint8_t* o, uint16_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); }
  static void put32(uint8_t* o, uint32_t v) { put16(o, (uint16_t)v); put16(o + 2, (uint16_t)(v >> 16)); }
  bool inside(int i, int j) const { return i >= 0 && j >= 0 && i < side_ && j < side_; }
  int ci(float xcm) const { return (int)floorf(xcm / CELL_CM) + side_ / 2; }

  bool add(int i, int j, int delta) {
    if (!inside(i, j)) return false;
    int8_t& c = g_[(size_t)j * side_ + i];
    int v = c + delta;
    if (v < L_MIN) v = L_MIN;
    if (v > L_MAX) v = L_MAX;
    if (v == c) return false;
    uint8_t before = code(c);
    c = (int8_t)v;
    uint16_t ui = (uint16_t)i, uj = (uint16_t)j;
    if (i0_ == 0xFFFF) { i0_ = i1_ = ui; j0_ = j1_ = uj; }   // أول مربع معروف
    else {
      if (ui < i0_) i0_ = ui;
      if (ui > i1_) i1_ = ui;
      if (uj < j0_) j0_ = uj;
      if (uj > j1_) j1_ = uj;
    }
    return code(c) != before;                 // تغيّر ما يراه التطبيق
  }

  // تحت السيارة لا عائق (دائرة نصف قطرها 10 سم)
  bool markRobot() {
    bool ch = false;
    int ic = ci(x_), jc = ci(y_);
    for (int dj = -2; dj <= 2; dj++)
      for (int di = -2; di <= 2; di++)
        if (di * di + dj * dj <= 5) ch |= add(ic + di, jc + dj, -20);
    return ch;
  }

  bool addPath() {
    float dx = x_ - lastPx_, dy = y_ - lastPy_;
    if (dx * dx + dy * dy < (float)(CELL_CM * CELL_CM)) return false;
    lastPx_ = x_; lastPy_ = y_;
    px_[pathHead_] = clamp16(x_); py_[pathHead_] = clamp16(y_);
    pathHead_ = (uint16_t)((pathHead_ + 1) % PATH_POINTS);
    if (pathN_ < PATH_POINTS) pathN_++;
    return true;
  }

  // قراءة سونار d سم والرأس على زاوية p (90 أمام ، 30 يمين ، 150 يسار)
  bool sonar(float d, int32_t p) {
    bool ch = false;
    bool far = d >= FAR_CM;
    float freeTo = far ? (float)FAR_FREE_CM : d - CELL_CM;   // ما قبل العائق فارغ (نقف قبله بمربع)
    float th = deg2rad(th_);
    float ox = x_ + SONAR_FWD_CM * sinf(th), oy = y_ + SONAR_FWD_CM * cosf(th);
    float bearing = th_ + (float)(90 - p);
    static const int8_t SPREAD[5] = {-8, -4, 0, 4, 8};   // مخروط HC-SR04 تقريبًا ±8°
    for (int r = 0; r < 5; r++) {
      bool mid = SPREAD[r] == 0;
      float b = deg2rad(bearing + SPREAD[r]);
      float sx = sinf(b), sy = cosf(b);
      int lastI = -99999, lastJ = -99999;
      int freeDelta = far ? (mid ? -3 : -1) : (mid ? -6 : -3);
      for (float s = 0.f; s < freeTo; s += CELL_CM * 0.5f) {
        int i = ci(ox + s * sx), j = ci(oy + s * sy);
        if (i == lastI && j == lastJ) continue;
        lastI = i; lastJ = j;
        ch |= add(i, j, freeDelta);
      }
      // نهاية الشعاع: العائق في مكان ما على قوس المخروط
      if (!far) ch |= add(ci(ox + d * sx), ci(oy + d * sy), mid ? 30 : 12);
    }
    return ch;
  }

  int8_t*  g_ = nullptr;
  uint16_t side_ = 0;
  float    top_ = 60.f;                 // المعامل 16 الافتراضي في الأردوينو
  float    x_ = 0, y_ = 0, th_ = 0, th0_ = 0, vEst_ = 0;
  float    yaw_ = 0, yawRaw_ = 0;
  bool     haveYaw_ = false;
  uint32_t lastMs_ = 0;
  int32_t  lastP_ = -1;
  uint32_t pSinceMs_ = 0;               // منذ متى الرأس على زاويته الحالية
  bool     active_ = false, started_ = false, lost_ = false;
  uint32_t rev_ = 0;
  int16_t  px_[PATH_POINTS], py_[PATH_POINTS];
  uint16_t pathN_ = 0, pathHead_ = 0;
  float    lastPx_ = 1e9f, lastPy_ = 1e9f;
  uint16_t i0_ = 0xFFFF, j0_ = 0xFFFF, i1_ = 0, j1_ = 0;
};

}  // namespace nm

#endif  // NASSAR_MAP_CORE_H
