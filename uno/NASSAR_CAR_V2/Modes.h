/*
 * Modes — أوضاع التشغيل والمهام (كلها بلا انتظار):
 *   STANDBY خمول ، MANUAL يدوي ، LINE تتبع الخط ، OBSTACLE تجنّب العوائق ،
 *   FOLLOW متابعة جسم ، DANCE رقص
 * ومهام تعمل فوق الوضع اليدوي: لفّ بزاوية (turn) ، مسح راداري (scan) ، قياس السرعة القصوى (calibrate).
 *
 * كل ما يحتاج ردًا عند الانتهاء (لفّ، مسح، قياس، لون بمدة) يحفظ رقم التسلسل H
 * ويرسل {H_ok} (أو النتيجة) أو {H_err<رمز>} حين يكتمل.
 */
#ifndef MODES_H
#define MODES_H

#include <Arduino.h>
#include "Config.h"
#include "Robot.h"

class Modes {
public:
  void begin();
  void update(uint32_t now);

  uint8_t mode() const     { return mode_; }
  uint8_t danceId() const  { return danceId_; }
  bool    scanning() const { return scan_.on; }
  bool    calibrating() const { return cal_.st != 0; }

  // تبديل الوضع. يعيد 0 عند النجاح أو رمز ERR_*. arg = رقم الرقصة (0 = كلها بالتتابع)
  uint8_t setMode(uint8_t m, uint8_t arg = 0);
  // خمول فوري + إلغاء كل المهام (أمر N=100)
  void    stopAll();
  // انقطع الهاتف (أمر N=101): توقف القيادة اليدوية والمهام ، والأوضاع الذاتية تكمل
  void    linkLost();

  // الرقص: زمنه منذ بدايته بوحدات 8ms (يلتف) لتزامن موسيقى التطبيق ، والمقطع الجاري 1..5
  uint16_t danceClock(uint32_t now) const { return (uint16_t)((now - dT0_) >> 3); }
  uint8_t  danceRoutine() const { return dRoutine_; }

  // ── تحكم يدوي ── ttlMs = مهلة الأمان: يتوقف إن لم يتجدّد الأمر خلالها
  void drive(int16_t thr, int16_t steer, uint16_t ttlMs);

  // ── مهام ──
  uint8_t turn(int16_t deg, uint8_t speed, uint16_t timeoutMs, const char *h);
  uint8_t scan(int16_t from, int16_t to, uint8_t step, const char *h);
  // قياس السرعة القصوى بالسونار أمام جدار (الرد: {H_<سم/ث>} وتُحفظ في المعامل 16)
  uint8_t calibrate(const char *h);

  // لون LED بمدة: عند انتهاء المدة يُرسل {H_ok}
  void    ledTimedReply(const char *h);

  // نداءات الرجوع من Chassis (يجب أن تكون دوال ساكنة)
  static void cbTask(uint8_t code);
  static void cbMode(uint8_t code);

private:
  enum { TK_NONE = 0, TK_TURN, TK_SCAN, TK_CAL };
  enum { MK_NONE = 0, MK_DRIVE };

  void enterMode_(uint8_t m, uint8_t arg);
  void prepManual_();
  void beginTask_(uint8_t kind, const char *h);
  void endTask_(uint8_t err);
  void cancelScan_();
  void calStep_(uint32_t now);
  void calSolve_(bool nearWall);
  void calEnd_(uint8_t err, int16_t top);

  void manualStep_(uint32_t now);
  void lineStep_(uint32_t now);
  void obstacleStep_(uint32_t now);
  void followStep_(uint32_t now);
  void danceStep_(uint32_t now);
  void danceLoad_();
  void danceTick_();
  void scanStep_(uint32_t now);
  void sonarFault_(uint32_t now);

  uint8_t  mode_ = MODE_STANDBY;
  uint8_t  sub_ = 0;                 // الحالة الداخلية للوضع الحالي
  uint32_t subSince_ = 0;
  bool     ledIdle_ = false;
  uint32_t faultMs_ = 0;

  // يدوي
  struct {
    uint8_t  kind;
    int16_t  a, b;
    uint32_t expireAt;
  } man_ = {MK_NONE, 0, 0, 0};

  // مهام
  uint8_t  taskKind_ = TK_NONE;
  char     taskH_[H_MAX + 1] = {0};
  char     ledH_[H_MAX + 1] = {0};
  bool     ledReply_ = false;
  bool     turnDone_ = false;        // انتهاء لفّ داخلي (تجنّب/متابعة)
  uint8_t  turnCode_ = 0;

  // تتبّع الخط
  int8_t   lineLast_ = 0;            // آخر جهة رأينا الخط فيها: +1 يمين ، -1 يسار
  uint32_t lostSince_ = 0;

  // تجنّب العوائق / متابعة
  uint16_t distR_ = 0, distL_ = 0;
  int8_t   dir_ = 1;
  uint8_t  sIdx_ = 0;
  uint32_t lostAt_ = 0;
  uint16_t tgt_ = 0;                 // المتابعة: آخر مسافة للهدف (0 = بلا هدف)
  uint16_t bestCm_ = 0xFFFF;         // البحث: أقرب ما رأيناه ، وزاوية الرأس عنده
  uint8_t  bestA_ = 90;
  uint8_t  searches_ = 0;            // دورات البحث منذ فقد الهدف

  // رقص
  uint8_t  danceId_ = 0;
  uint8_t  dRoutine_ = 1;
  uint8_t  dStep_ = 0;               // الخطوة التالية في الجدول
  bool     dStarted_ = false;
  uint8_t  dMv_ = 0, dHd_ = 0, dLd_ = 0;   // أنماط الخطوة الحالية: الحركة ، الرأس ، الضوء
  uint8_t  dN_ = 2, dU_ = 0;         // طول الخطوة بالنقرات (125ms) ، والنقرة الحالية داخلها
  uint8_t  dHue_ = 0;
  uint16_t dQ_ = 0;                  // النقرات منذ بداية الرقصة
  uint32_t dT0_ = 0, dNext_ = 0;     // بداية الرقصة ، وموعد النقرة التالية
  int16_t  dL_ = 0, dR_ = 0;         // سرعة العجلتين الآن (تُعاد كل دورة ليعمل الحارس)

  // مسح راداري
  struct {
    bool    on;
    int16_t cur, to, step;
  } scan_ = {false, 0, 0, 0};

  // قياس السرعة القصوى: 1 توجيه الرأس وقياس المسافة ، 2 إقلاع واستقرار السرعة ، 3 نافذة القياس
  struct {
    uint8_t  st;
    uint8_t  seq;                    // آخر قياس سونار استُعمل
    uint8_t  n;                      // عدد القياسات في نافذة القياس
    uint8_t  k;                      // عدد قياسات السونار منذ بدء السير (يتشبّع عند 3)
    uint16_t t0, tw;                 // بدء السير ، بدء النافذة (مللي ثانية ، 16 بت تكفي لمهمة مدتها ثوانٍ)
    uint16_t tLast;                  // لحظة إطلاق آخر قياس سونار
    uint16_t tP1, tP2;               // آخر نقطتين (مسافة مرشَّحة + لحظتها) لحساب السرعة الآنية للأمان
    int16_t  dP1, dP2;
    uint32_t sTT, sTD, sDD;          // مجاميع الانحدار الخطي (t بالمللي ثانية من بدء النافذة ، d بالسم)
    uint16_t sT, sD, sPwm;           // ومجموع القدرة الفعلية للمحركات أثناء النافذة
  } cal_ = {};
};

extern Modes modes;

#endif
