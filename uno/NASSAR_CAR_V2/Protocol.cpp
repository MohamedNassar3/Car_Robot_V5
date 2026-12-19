#include "Protocol.h"
#include "Modes.h"
#include "Chassis.h"
#include "Motors.h"
#include "Sonar.h"
#include "Gyro.h"
#include "Sensors.h"
#include "Head.h"
#include "Leds.h"
#include <math.h>

Protocol protocol;

// ═════════════════════════════════════════════════════════════════════
//  بانٍ للإطارات الصادرة (بدون printf ولا String لتوفير الذاكرة)
// ═════════════════════════════════════════════════════════════════════
struct Out {
  char    b[OUT_MAX];
  uint8_t n;
  bool    over;

  Out() : n(0), over(false) {}

  void c(char ch) {
    if (n < OUT_MAX) b[n++] = ch;
    else over = true;
  }
  void s(const char *p) {
    while (*p) c(*p++);
  }
  void i(int32_t v) {
    uint32_t u;
    if (v < 0) { c('-'); u = (uint32_t)(-(v + 1)) + 1UL; }
    else       { u = (uint32_t)v; }
    char t[10];
    uint8_t k = 0;
    do { t[k++] = (char)('0' + (u % 10)); u /= 10; } while (u && k < sizeof(t));
    while (k) c(t[--k]);
  }
  void key(char k)               { c('"'); c(k); c('"'); c(':'); }
  void kv(char k, int32_t v)     { key(k); i(v); }
  void ks(char k, const char *v) { key(k); c('"'); s(v); c('"'); }
};

static inline bool hasH(const char *h) { return h && h[0]; }

// ═════════════════════════════════════════════════════════════════════
//  الطابور الحلقي للإرسال (لا يحجب أبدًا)
// ═════════════════════════════════════════════════════════════════════
void Protocol::begin() {
  Serial.begin(SERIAL_BAUD);
#if F_CPU == 16000000UL && SERIAL_BAUD == 57600UL
  // نواة Arduino تُطفئ مضاعِف السرعة (U2X) عند 57600 بالذات (لأجل محمّلات قديمة) فيصير خطأ التوقيت 2.1% ؛
  // نعيده: 16MHz ÷ (8 × 35) = 57143 ، أي خطأ 0.8% فقط ، واتصال أثبت مع لوحة الكاميرا
  UCSR0A = _BV(U2X0);
  UBRR0  = 34;
#endif
  while (Serial.available() > 0) Serial.read();
  rxn_ = 0;
  inFrame_ = false;
  qHead_ = qTail_ = qCount_ = 0;
  drops_ = 0;
  lastTelem_ = millis();
}

// الإطار يدخل الطابور كاملًا أو لا يدخل أبدًا (حتى لا يخرج إطار مقطوع).
// إطارات الحالة الدورية أقل أولوية: تُسقط أولًا حين يقترب الطابور من الامتلاء.
void Protocol::send_(const char *b, uint8_t n, bool lowPriority) {
  if (n == 0) return;
  uint8_t freeB = (uint8_t)(TXQ_SIZE - qCount_);
  if (n > freeB || (lowPriority && freeB < (uint8_t)(n + 48))) {
    if (drops_ < 255) drops_++;
    return;
  }
  for (uint8_t k = 0; k < n; k++) {
    q_[qHead_] = (uint8_t)b[k];
    if (++qHead_ >= TXQ_SIZE) qHead_ = 0;
  }
  qCount_ = (uint8_t)(qCount_ + n);
}

void Protocol::drain_() {
  int avail = Serial.availableForWrite();
  while (qCount_ > 0 && avail > 0) {
    Serial.write(q_[qTail_]);
    if (++qTail_ >= TXQ_SIZE) qTail_ = 0;
    qCount_--;
    avail--;
  }
}

// ═════════════════════════════════════════════════════════════════════
//  الردود
// ═════════════════════════════════════════════════════════════════════
void Protocol::word(const char *h, const char *w) {
  Out o;
  o.c('{');
  if (hasH(h)) { o.s(h); o.c('_'); }
  o.s(w);
  o.c('}');
  if (!o.over) send_(o.b, o.n, false);
}

void Protocol::ok(const char *h) {
  if (hasH(h)) word(h, "ok");
}

void Protocol::err(const char *h, uint8_t code) {
  if (!hasH(h)) return;
  Out o;
  o.c('{'); o.s(h); o.s("_err"); o.i(code); o.c('}');
  if (!o.over) send_(o.b, o.n, false);
}

void Protocol::done(const char *h, uint8_t code) {
  if (code == 0) ok(h);
  else           err(h, code);
}

void Protocol::num(const char *h, int32_t v) {
  if (!hasH(h)) return;
  Out o;
  o.c('{'); o.s(h); o.c('_'); o.i(v); o.c('}');
  if (!o.over) send_(o.b, o.n, false);
}

void Protocol::scanPoint(int16_t angle, uint16_t cm) {
  Out o;
  o.c('{'); o.kv('A', angle); o.c(','); o.kv('C', cm); o.c('}');
  if (!o.over) send_(o.b, o.n, false);
}

void Protocol::bootFrame(uint8_t resetFlags) {
  Out o;
  o.c('{'); o.kv('B', resetFlags); o.c('}');
  send_(o.b, o.n, false);
}

void Protocol::sendInfo(const char *h) {
  Out o;
  o.c('{');
  if (hasH(h)) { o.ks('H', h); o.c(','); }
  o.ks('I', FW_NAME);          o.c(',');
  o.ks('V', FW_VERSION);       o.c(',');
  o.kv('W', PROTO_VERSION);    o.c(',');
  o.kv('G', gyro.ok() ? 1 : 0); o.c(',');
  o.kv('U', sonar.ok() ? 1 : 0); o.c(',');
  o.kv('X', drops_);
  o.c('}');
  if (!o.over) send_(o.b, o.n, false);
}

// إطار الحالة (مفاتيح بحرف واحد، أحرف صغيرة):
//  m الوضع ، d المسافة سم (0 = غير معروفة) ، v البطارية بالسنتي-فولت ، y الاتجاه بعُشر الدرجة،
//  s حساسات الخط (يسار=1 ، وسط=2 ، يمين=4) ، p زاوية الرأس ، f أعلام ، a/b سرعة العجلة اليسرى/اليمنى
//  f: 1 مرفوعة ، 2 بطارية ضعيفة ، 4 الحارس يمنع التقدّم ، 8 الجيرو يعمل ، 16 السونار يعمل ،
//     32 لفّ جارٍ ، 64 مسح جارٍ ، 128 الحارس مفعّل
//  g/h (البروتوكول 3): حدّا الحارس الآن بالسم حسب السرعة الفعلية — g خط «الخطر» (كبح فوري) ، h بداية «التباطؤ»
//  k/j (البروتوكول 5 ، في وضع الرقص فقط): k زمن الرقصة منذ بدايتها بوحدات 8ms (تلتف عند 65536) لتزامن الموسيقى ،
//      و j رقم المقطع الجاري (1..5)
void Protocol::sendTelemetry() {
  uint32_t now = millis();
  uint16_t f = 0;
  if (sensors.lifted())       f |= 1;
  if (sensors.battLow())      f |= 2;
  if (chassis.guardBlocking()) f |= 4;
  if (gyro.ok())              f |= 8;
  if (sonar.ok())             f |= 16;
  if (chassis.turning())      f |= 32;
  if (modes.scanning())       f |= 64;
  if (P.guardOn)              f |= 128;

  // الاتجاه بعُشر الدرجة ملفوفًا إلى ±180° (بالأعداد الصحيحة بدل fmodf لتوفير ~220 بايت من الفلاش)
  int32_t y10 = (int32_t)(gyro.yaw() * 10.0f) % 3600L;
  if (y10 > 1800) y10 -= 3600;
  else if (y10 < -1800) y10 += 3600;

  Out o;
  o.c('{');
  o.kv('m', modes.mode());                                  o.c(',');
  o.kv('d', sonar.valid(now, 500) ? sonar.cm() : 0);        o.c(',');
  o.kv('v', (int32_t)(sensors.battV() * 100.0f + 0.5f));    o.c(',');
  o.kv('y', y10);                                           o.c(',');
  o.kv('s', (sensors.lineL() ? 1 : 0) | (sensors.lineM() ? 2 : 0) | (sensors.lineR() ? 4 : 0)); o.c(',');
  o.kv('p', head.panAngle());                               o.c(',');
  o.kv('f', f);                                             o.c(',');
  o.kv('a', motors.left());                                 o.c(',');
  o.kv('b', motors.right());                                o.c(',');
  o.kv('g', chassis.guardStopNow());                        o.c(',');
  o.kv('h', chassis.guardSlowNow());
  if (modes.mode() == MODE_DANCE) {
    o.c(','); o.kv('k', modes.danceClock(now));
    o.c(','); o.kv('j', modes.danceRoutine());
  }
  o.c('}');
  if (!o.over) send_(o.b, o.n, true);
}

// ═════════════════════════════════════════════════════════════════════
//  تحليل الأوامر الواردة
// ═════════════════════════════════════════════════════════════════════
struct Cmd {
  char    h[H_MAX + 1];
  bool    hasH;
  bool    hasN;
  int16_t n;
  int32_t d[4];
  int32_t t;
  uint8_t has;          // البتات 0..3 = وجود D1..D4 ، البت 4 = وجود T
};

#define HAS_D(k)  (c.has & (1 << (k)))   // k = 0..3
#define HAS_T     (c.has & 16)

static int32_t parseInt(const char *s, uint8_t len) {
  uint8_t i = 0;
  bool neg = false;
  while (i < len && s[i] == ' ') i++;
  if (i < len && (s[i] == '-' || s[i] == '+')) { neg = (s[i] == '-'); i++; }
  int32_t v = 0;
  while (i < len && s[i] >= '0' && s[i] <= '9') {
    if (v < 100000000L) v = v * 10 + (s[i] - '0');          // نُشبّع عند ~1e9 بدل الفيض
    i++;
  }
  return neg ? -v : v;
}

// إطار مسطّح: {"key":value,"key":"value",...}. يتجاهل المفاتيح غير المعروفة والمسافات.
static bool parseCmd(const char *s, uint8_t n, Cmd &c) {
  c.h[0] = 0;
  c.hasH = c.hasN = false;
  c.n = 0;
  c.t = 0;
  c.has = 0;
  for (uint8_t k = 0; k < 4; k++) c.d[k] = 0;

  uint8_t i = 1;                                             // بعد {
  while (i < n) {
    while (i < n && (s[i] == ',' || s[i] == ' ')) i++;
    if (i >= n || s[i] == '}') break;
    if (s[i] != '"') return false;
    i++;

    char k0 = 0, k1 = 0;
    uint8_t kn = 0;
    while (i < n && s[i] != '"') {
      if (kn == 0) k0 = s[i];
      else if (kn == 1) k1 = s[i];
      if (kn < 3) kn++;
      i++;
    }
    if (i >= n) return false;
    i++;                                                     // " الإغلاق
    while (i < n && s[i] == ' ') i++;
    if (i >= n || s[i] != ':') return false;
    i++;
    while (i < n && s[i] == ' ') i++;

    uint8_t vs, ve;
    if (i < n && s[i] == '"') {                              // قيمة نصية (نقبل الأرقام بين علامتي اقتباس)
      i++;
      vs = i;
      while (i < n && s[i] != '"') i++;
      ve = i;
      if (i < n) i++;
    } else {
      vs = i;
      while (i < n && s[i] != ',' && s[i] != '}') i++;
      ve = i;
    }
    while (ve > vs && s[ve - 1] == ' ') ve--;

    if (kn == 1 && k0 == 'H') {
      uint8_t j = 0;
      for (uint8_t p = vs; p < ve && j < H_MAX; p++) {
        char ch = s[p];
        if (ch > 32 && ch < 127) c.h[j++] = ch;
      }
      c.h[j] = 0;
      c.hasH = (j > 0);
    } else if (kn == 1 && k0 == 'N') {
      c.n = (int16_t)rclamp(parseInt(s + vs, ve - vs), -32768, 32767);
      c.hasN = true;
    } else if (kn == 2 && k0 == 'D' && k1 >= '1' && k1 <= '4') {
      uint8_t idx = (uint8_t)(k1 - '1');
      c.d[idx] = parseInt(s + vs, ve - vs);
      c.has |= (uint8_t)(1 << idx);
    } else if (kn == 1 && k0 == 'T') {
      c.t = parseInt(s + vs, ve - vs);
      c.has |= 16;
    }
  }
  return c.hasN;
}

// ═════════════════════════════════════════════════════════════════════
//  تنفيذ الأوامر
// ═════════════════════════════════════════════════════════════════════
static void dispatch(const Cmd &c) {
  const char *h = c.hasH ? c.h : 0;
  const int32_t d1 = c.d[0], d2 = c.d[1], d3 = c.d[2];

  switch (c.n) {

    case 100:   // إيقاف فوري وإلغاء كل شيء (زر «إيقاف» في التطبيق)
      modes.stopAll();
      protocol.ok(h);
      break;

    case 101:   // انقطع الهاتف (ترسله لوحة الكاميرا ، أو التطبيق حين يُخفى): توقف القيادة اليدوية والمهام فقط ،
                // أما الأوضاع الذاتية (خط ، تجنّب ، متابعة ، رقص) فتكمل — كما لو بدأت من زر اللوحة
      modes.linkLost();
      protocol.ok(h);
      break;

    // ───────── أوامر NASSAR ─────────

    case 10:    // قيادة بالجويستيك: D1 = أمام/خلف (-255..255) ، D2 = انعطاف (+ يمين). تنتهي بعد deadmanMs
      modes.drive((int16_t)rclamp(d1, -255, 255), (int16_t)rclamp(d2, -255, 255), P.deadmanMs);
      protocol.ok(h);
      break;

    case 11: {  // تبديل الوضع: D1 = 0 خمول ، 1 يدوي ، 2 خط ، 3 تجنّب ، 4 متابعة ، 5 رقص (D2 = رقم الرقصة)
      uint8_t e = modes.setMode((uint8_t)rclamp(d1, 0, 255), (uint8_t)rclamp(d2, 0, 255));
      protocol.done(h, e);
      break;
    }

    case 12:    // D1 = 0 فحص اتصال {pong} ، غير ذلك معلومات الجهاز
      if (HAS_D(0) && d1 == 0) protocol.word(h, "pong");
      else                     protocol.sendInfo(h);
      break;

    case 13: {  // لفّ بالجيرو: D1 = زاوية (+ يمين) ، D2 = سرعة (0 = افتراضي) ، T = مهلة ms. الرد عند الانتهاء
      uint8_t e = modes.turn((int16_t)rclamp(d1, -720, 720), (uint8_t)rclamp(d2, 0, 255),
                             (uint16_t)rclamp(c.t, 0, 65535), h ? h : "");
      if (e) protocol.err(h, e);
      break;
    }

    case 14: {  // مسح راداري: D1 من (افتراضي 10) ، D2 إلى (170) ، D3 خطوة. نقاط {"A":..,"C":..} ثم {H_ok}
      uint8_t e = modes.scan((int16_t)(HAS_D(0) ? d1 : 10), (int16_t)(HAS_D(1) ? d2 : 170),
                             (uint8_t)rclamp(HAS_D(2) ? d3 : 0, 0, 255), h ? h : "");
      if (e) protocol.err(h, e);
      break;
    }

    case 15: {  // الرأس: D1 = زاوية الرأس (D2 كانت للإمالة: أُزيلت في الإصدار 2.3 وتُتجاهل)
      if (modes.scanning() || modes.calibrating() || modes.mode() == MODE_OBSTACLE || modes.mode() == MODE_FOLLOW) {
        protocol.err(h, ERR_BUSY);
        break;
      }
      if (HAS_D(0)) head.pan((int16_t)rclamp(d1, 0, 180));
      protocol.ok(h);
      break;
    }

    case 16: {  // معامل: D1 = رقمه ، D2 = القيمة الجديدة (احذفها للقراءة فقط). الرد: القيمة الحالية (وتُحفظ في EEPROM)
                // D1 = 0 مع D2 = 1: كل الإعدادات إلى قيمها الافتراضية ومسح المحفوظ منها. الرد {H_ok}
      int32_t v;
      if (HAS_D(0) && d1 == 0 && HAS_D(1) && d2 == 1) {
        if (modes.calibrating()) { protocol.err(h, ERR_BUSY); break; }
        paramsReset();
        protocol.ok(h);
        break;
      }
      if (d1 < 1 || d1 > 255) { protocol.err(h, ERR_ARG); break; }
      if (HAS_D(1) && !paramSet((uint8_t)d1, d2)) { protocol.err(h, ERR_ARG); break; }
      if (!paramGet((uint8_t)d1, v)) { protocol.err(h, ERR_ARG); break; }
      protocol.num(h, v);
      break;
    }

    case 17:    // لون LED: D1 D2 D3 = R G B ، T = مدة ms (0 = حتى التغيير) ؛ D1 سالب = رجوع للون الوضع
      if (HAS_D(0) && d1 < 0) {
        leds.clearManual();
        modes.ledTimedReply(0);
        protocol.ok(h);
      } else {
        uint32_t ttl = HAS_T ? (uint32_t)rclamp(c.t, 0, 600000L) : 0;
        leds.setManual((uint8_t)rclamp(d1, 0, 255), (uint8_t)rclamp(d2, 0, 255), (uint8_t)rclamp(d3, 0, 255), ttl);
        if (ttl && h) {
          modes.ledTimedReply(h);
        } else {
          modes.ledTimedReply(0);
          protocol.ok(h);
        }
      }
      break;

    case 18: {  // رقص: D1 = رقم الرقصة (0 = كلها بالتتابع)
      uint8_t e = modes.setMode(MODE_DANCE, (uint8_t)rclamp(d1, 0, 255));
      protocol.done(h, e);
      break;
    }

    case 19:    // حالة فورية
      protocol.sendTelemetry();
      break;

    case 20:    // الجيرو: D1 = 0 معايرة (والروبوت ساكن) ، D1 = 1 تصفير الاتجاه
      if (d1 == 0) {
        if (!motors.idle() || chassis.turning() || modes.calibrating()) { protocol.err(h, ERR_BUSY); break; }
        if (gyro.calibrate()) protocol.ok(h);
        else                  protocol.err(h, ERR_UNAVAILABLE);
      } else if (d1 == 1) {
        gyro.zeroYaw();
        protocol.ok(h);
      } else {
        protocol.err(h, ERR_ARG);
      }
      break;

    case 24: {  // قياس السرعة القصوى أمام جدار (1 إلى 1.9 م). الرد عند الانتهاء: {H_<سم/ث>} وتُحفظ في المعامل 16
      uint8_t e = modes.calibrate(h ? h : "");
      if (e) protocol.err(h, e);
      break;
    }

    default:    // ومنها أوامر التطبيق القديم (1..8 ، 21..23 ، 101..110): أُزيلت في الإصدار 2.2
      protocol.err(h, ERR_UNKNOWN);
      break;
  }
}

// ═════════════════════════════════════════════════════════════════════
//  الاستقبال: آلة حالات بايت ببايت
// ═════════════════════════════════════════════════════════════════════
void Protocol::pollRx_() {
  uint8_t budget = 48;                                       // حدّ لكل دورة حتى لا تطول
  while (budget-- && Serial.available() > 0) {
    int ch = Serial.read();
    if (ch < 0) break;
    if (ch == '{') {                                         // أي { تبدأ إطارًا جديدًا (إعادة مزامنة)
      rxn_ = 0;
      inFrame_ = true;
      rx_[rxn_++] = '{';
      continue;
    }
    if (!inFrame_) continue;
    if (rxn_ >= RX_FRAME_MAX) {                              // أطول من المسموح: نهمله
      inFrame_ = false;
      continue;
    }
    rx_[rxn_++] = (char)ch;
    if (ch == '}') {
      inFrame_ = false;
      // إطارات الأوامر تبدأ بـ {" ؛ وأي إطار آخر يُتجاهل بصمت
      if (rxn_ >= 5 && rx_[1] == '"') {
        Cmd c;
        if (parseCmd(rx_, rxn_, c)) dispatch(c);
      }
    }
  }
}

void Protocol::update(uint32_t now) {
  pollRx_();
  if (P.telemHz) {
    uint16_t period = 1000U / P.telemHz;
    if ((uint32_t)(now - lastTelem_) >= period) {
      lastTelem_ = now;
      sendTelemetry();
    }
  }
  drain_();
}
