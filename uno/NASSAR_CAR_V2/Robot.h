/*
 * Robot.h — الأنواع المشتركة والمعاملات القابلة للتغيير أثناء التشغيل
 */
#ifndef ROBOT_H
#define ROBOT_H

#include <Arduino.h>
#include "Config.h"

// أوضاع التشغيل (هذه الأرقام جزء من بروتوكول التطبيق — لا تغيّرها)
enum Mode : uint8_t {
  MODE_STANDBY  = 0,   // خمول
  MODE_MANUAL   = 1,   // تحكم يدوي (التطبيق)
  MODE_LINE     = 2,   // تتبع الخط
  MODE_OBSTACLE = 3,   // تجنّب العوائق
  MODE_FOLLOW   = 4,   // متابعة جسم أمامه
  MODE_DANCE    = 5,   // رقص
  MODE_COUNT    = 6
};

// رموز الأخطاء في الردود: {H_err<رمز>} (هذه الأرقام جزء من بروتوكول التطبيق — لا تغيّرها)
enum ErrCode : uint8_t {
  ERR_NONE        = 0,
  ERR_ARG         = 1,   // قيمة خارج المدى أو ناقصة
  ERR_BUSY        = 2,   // مهمة أخرى جارية (لفّ/مسح) أو الوضع الحالي لا يسمح
  ERR_UNKNOWN     = 3,   // أمر غير معروف
  ERR_UNAVAILABLE = 4,   // حساس غير موصول أو غير جاهز
  ERR_CANCELLED   = 5,   // أُلغيت المهمة بأمر آخر
  ERR_TIMEOUT     = 6,   // انتهت مهلة المهمة قبل إكمالها
  ERR_SPACE       = 7,   // معايرة السرعة: لا يوجد جدار أمام السيارة على بعد 1.3 إلى 1.9 م (أو لم تكفِ المسافة)
  ERR_MEASURE     = 8    // معايرة السرعة: فشل القياس (السيارة لم تقترب من الجدار كما يجب)
};

static inline int32_t rclamp(int32_t v, int32_t lo, int32_t hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// معاملات يمكن تغييرها من التطبيق بالأمر N=16 (انظر README).
// تُحفظ في EEPROM فتبقى بعد الإطفاء ، ما عدا 2 (الحارس) و5 (معدل الحالة): يعودان لقيمة الإقلاع في كل تشغيل.
struct Params {
  uint8_t  maxSpeed;      //  1  أقصى سرعة عامة 0..255
  bool     guardOn;       //  2  حارس التصادم
  uint8_t  guardStopCm;   //  3  مسافة الإيقاف (أقل مسافة ؛ في الوضع الديناميكي تزيد عليها مسافة السرعة)
  uint8_t  guardSlowCm;   //  4  مسافة بدء التباطؤ الثابتة (تُستعمل فقط حين يكون 15 = 0)
  uint8_t  telemHz;       //  5  معدل إرسال الحالة (0 = متوقف)
  bool     ramp;          //  6  التسارع المتدرّج (الأزمنة في 18..20) ؛ 0 = استجابة فورية
  uint8_t  ledBright;     //  7  سطوع LED
  uint16_t lineS;         //  8  عتبة حساسية الخط (الأصل 250)
  uint16_t deadmanMs;     //  9  مهلة الأمان لأوامر القيادة
  uint8_t  obstacleCm;    // 10  مسافة التجنّب
  uint8_t  autoSpeed;     // 11  سرعة التجنّب
  uint8_t  lineSpeed;     // 12  سرعة تتبع الخط
  bool     holdHeading;   // 13  تثبيت الاتجاه بالجيرو
                          // 14  محجوز (كان سرعة عصا التطبيق القديم ، أُزيل في الإصدار 2.2)
  bool     guardDyn;      // 15  مسافة الحارس حسب السرعة اللحظية
  uint8_t  topSpeedCms;   // 16  سرعة السيارة الفعلية بأقصى قدرة (سم/ث) — أساس تقدير السرعة
  uint8_t  brakeCm;       // 17  مسافة الكبح المريح من أقصى سرعة (سم)
  uint16_t launchMs;      // 18  زمن الإقلاع: من الوقوف إلى أقصى سرعة
  uint16_t stopMs;        // 19  زمن التوقف عند إفلات العصا: من أقصى سرعة إلى الوقوف
  uint16_t turnMs;        // 20  زمن بلوغ أقصى سرعة دوران
};

extern Params P;

void paramsDefaults();
void paramsApply();                       // يطبّق القيم على الوحدات
bool paramGet(uint8_t id, int32_t &v);
bool paramSet(uint8_t id, int32_t v);     // يتحقق من المدى ويطبّق ، ثم يُحفظ في EEPROM بعد لحظات
bool paramsLoad();                        // عند الإقلاع: آخر نسخة سليمة من EEPROM (false = لا توجد ⇒ القيم الافتراضية)
void paramsReset();                       // القيم الافتراضية ومسح النسخ المحفوظة (أمر N=16 D1=0 D2=1)
void paramsService(uint32_t now);         // في كل دورة: الحفظ المؤجّل ، بايت واحد في كل مرة بلا انتظار

#endif
