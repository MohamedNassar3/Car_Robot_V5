/*
 * Gyro — الجيروسكوب (MPU6050 أو QMI8658C ، يُكتشف تلقائيًا): زاوية الاتجاه (yaw) بالدرجات
 * الاتفاقية: الزاوية الموجبة = دوران نحو اليمين (مع عقارب الساعة)،
 * تمامًا كما يفترضه مُتحكّم الخط المستقيم في الكود الأصلي للكيت.
 */
#ifndef GYRO_H
#define GYRO_H

#include <Arduino.h>
#include "Config.h"

class Gyro {
public:
  bool begin();                               // في setup فقط (~0.7 ث)
  bool calibrate();                           // الروبوت ساكن! يعيد false إن كان يتحرك
  void update(uint32_t nowUs, bool stationary);

  float yaw()  const { return yaw_; }         // درجات (غير مطوية)
  float rate() const { return rate_; }        // درجة/ثانية
  bool  ok()   const { return present_ && healthy_; }
  void  zeroYaw()    { yaw_ = 0; }

private:
  bool present_ = false;
  bool healthy_ = false;
  uint8_t errs_ = 0;
  float bias_ = 0;
  float yaw_ = 0;
  float rate_ = 0;
  uint32_t lastUs_ = 0;
};

extern Gyro gyro;

#endif
