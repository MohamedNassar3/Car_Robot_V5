/*
 * Motors — تشغيل محركَي TB6612 بحسابات تسارع وتقدير للسرعة الفعلية
 * القيم دائمًا بين -255 و +255 (موجب = للأمام). A = اليمين ، B = اليسار.
 *
 * الحركة تُحسب كمركّبتين ثم تُخلط إلى العجلتين:
 *   V أمامية = (يسار + يمين) ÷ 2   ،   W دوران = (يسار − يمين) ÷ 2   (W موجب = نحو اليمين)
 *   • الإقلاع (V تكبر):  تجاوز منطقة الخمول ثم تسارع بمنحنى S (التسارع نفسه يتدرّج) خلال «زمن الإقلاع»
 *   • التوقف (V تصغر):   تباطؤ ثابت خلال «زمن التوقف» ؛ وتخفيض الحارس (urgent) فوري
 *   • الالتفاف (W):      تسارع دوراني مستقل خلال «زمن الدوران» ، وإنهاؤه أسرع بمعامل TURN_STOP_FACTOR
 * فصل المركّبتين يجعل الدخول في المنعطف والخروج منه متناظرًا (لا تسبق عجلةٌ الأخرى فتنحرف السيارة).
 * الحسابات بأعداد صحيحة بفاصلة ثابتة (×128) لتوفير ذاكرة البرنامج ووقت المعالج.
 */
#ifndef MOTORS_H
#define MOTORS_H

#include <Arduino.h>
#include "Config.h"

class Motors {
public:
  void begin();

  // الهدف المطلوب ؛ حسابات التسارع توصل الخرج الفعلي إليه.
  // urgent = تخفيض فرضه الحارس: المركّبة الأمامية تهبط إليه فورًا دون انتظار زمن التوقف المريح.
  void setTarget(int16_t left, int16_t right, bool urgent = false);

  // إيقاف فوري بلا تدرّج (طوارئ)
  void stopNow();

  // يُستدعى في كل دورة
  void update(uint32_t now);

  void setMaxSpeed(uint8_t m) { maxSpeed_ = m; }
  void setRamp(bool on)       { ramp_ = on; }
  void setTimes(uint16_t launchMs, uint16_t stopMs, uint16_t turnMs);
  void setTopSpeed(uint8_t cms) { topCms_ = cms; }

  int16_t left()  const { return curL_; }
  int16_t right() const { return curR_; }
  bool idle() const { return curL_ == 0 && curR_ == 0 && tgtL_ == 0 && tgtR_ == 0; }
  uint32_t lastActiveMs() const { return lastActiveMs_; }

  // السرعة الأمامية الفعلية المقدّرة (سم/ث ، موجب = للأمام): نموذج المحرك + جهد البطارية + القصور الذاتي
  int16_t speedCms() const { return (int16_t)(vEst_ / 256); }
  // تصحيح جهد البطارية الحالي (× 256 ؛ 256 = الجهد الاسمي 7.4V)
  int16_t battK() const { return battK_; }
  // PWM لازم لسرعة أمامية معيّنة (سم/ث) — النموذج نفسه ، يستعمله الحارس
  int16_t pwmForCms(int16_t cms) const;

private:
  int16_t scale_(int16_t v) const;
  int32_t cms256_(int16_t pwm) const;     // سرعة أمامية عند PWM (سم/ث × 256)
  void write_();

  int16_t  tgtL_ = 0, tgtR_ = 0;     // الهدف (بعد سقف السرعة)
  int16_t  curL_ = 0, curR_ = 0;     // الخرج الفعلي
  int16_t  wL_ = 0, wR_ = 0;         // آخر قيمة كُتبت للعتاد
  int16_t  v_ = 0, w_ = 0;           // المركّبتان الحاليتان (PWM × 128)
  uint16_t rUp_ = 90, rDown_ = 137, rTurn_ = 163;   // المعدلات: (PWM × 128) لكل مللي ثانية
  uint16_t jerkMs_ = LAUNCH_JERK_MS;
  uint16_t launchT_ = 0;             // مللي ثوانٍ منذ بدء التسارع (لمنحنى S)
  int32_t  vEst_ = 0;                // السرعة المقدّرة (سم/ث × 256)
  int16_t  battK_ = 256;             // تصحيح جهد البطارية (× 256)
  uint8_t  topCms_ = 60;
  bool     urgent_ = false;
  bool     wStby_ = true;
  bool     dirty_ = true;
  uint8_t  maxSpeed_ = 255;
  bool     ramp_ = true;
  uint32_t lastMs_ = 0;
  uint32_t lastActiveMs_ = 0;
};

extern Motors motors;

#endif
