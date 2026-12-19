#include "Gyro.h"
#include <Wire.h>
#include <avr/wdt.h>

Gyro gyro;

// ── شريحتان ممكنتان على الشيلد ، ويُكتشف الموجود منهما تلقائيًا عند الإقلاع ──
// MPU6050: العنوان 0x68 ، سجل الهوية 0x75 ، سرعة الدوران حول Z في 0x47/0x48 (البايت المرتفع أولًا)
#define MPU_WHO_AM_I 0x75
#define MPU_PWR_MGMT 0x6B
#define MPU_CONFIG   0x1A
#define MPU_GYRO_CFG 0x1B
#define MPU_GZ_H     0x47
// QMI8658C: العنوان 0x6B ، سجل الهوية 0x00 ، سرعة الدوران حول Z في 0x3F/0x40 (البايت المنخفض أولًا)
#define QMI_WHO_AM_I 0x00
#define QMI_CTRL1    0x02
#define QMI_CTRL2    0x03
#define QMI_CTRL3    0x04
#define QMI_CTRL5    0x06
#define QMI_CTRL7    0x08
#define QMI_GZ_L     0x3F

static uint8_t g_addr = GYRO_ADDR_QMI;   // عنوان الشريحة المكتشفة
static bool    g_mpu  = false;           // true = MPU6050 ، false = QMI8658C
static float   g_lsb  = GYRO_LSB_QMI;    // وحدات القراءة الخام لكل درجة/ث

static bool i2cWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(g_addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool i2cRead(uint8_t reg, uint8_t *buf, uint8_t n) {
  Wire.beginTransmission(g_addr);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) return false;       // STOP ثم قراءة (كما تفعل I2Cdev)
  if (Wire.requestFrom(g_addr, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

// هل تجيب شريحة على هذا العنوان؟ (سجل الهوية لا يكون 0x00 ولا 0xFF)
static bool probe(uint8_t addr, uint8_t whoReg) {
  g_addr = addr;
  uint8_t id = 0;
  return i2cRead(whoReg, &id, 1) && id != 0x00 && id != 0xFF;
}

// سرعة الدوران الخام حول المحور Z (ترتيب البايتين يختلف بين الشريحتين)
static bool readZ(int16_t &raw) {
  uint8_t b[2];
  if (!i2cRead(g_mpu ? MPU_GZ_H : QMI_GZ_L, b, 2)) return false;
  raw = g_mpu ? (int16_t)(((uint16_t)b[0] << 8) | b[1])
              : (int16_t)(((uint16_t)b[1] << 8) | b[0]);
  return true;
}

bool Gyro::begin() {
  Wire.begin();
  Wire.setClock(GYRO_I2C_HZ);
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);   // إن علق خط I2C تفشل القراءة وتكمل الحلقة بدل أن تتجمد
#endif

  present_ = false;
  for (uint8_t i = 0; i < 10 && !present_; i++) {
    if (probe(GYRO_ADDR_MPU, MPU_WHO_AM_I))      { g_mpu = true;  present_ = true; }
    else if (probe(GYRO_ADDR_QMI, QMI_WHO_AM_I)) { g_mpu = false; present_ = true; }
    else delay(10);
  }
  if (!present_) return false;

  if (g_mpu) {
    g_lsb = GYRO_LSB_MPU;
    i2cWrite(MPU_PWR_MGMT, 0x01);  // إيقاظ الشريحة ، والساعة من جيرو X (أثبت من المذبذب الداخلي)
    i2cWrite(MPU_CONFIG,   0x03);  // مرشح تمرير منخفض ~44Hz يخفف اهتزاز المحركات
    i2cWrite(MPU_GYRO_CFG, 0x10);  // الجيرو ±1000 dps
  } else {
    g_lsb = GYRO_LSB_QMI;
    // نفس تسلسل الإعداد في الكود الأصلي
    i2cWrite(QMI_CTRL1, 0x40);     // تزايد العنوان تلقائيًا
    i2cWrite(QMI_CTRL7, 0x03);     // تفعيل مقياس التسارع + الجيرو
    i2cWrite(QMI_CTRL2, 0x04);     // مقياس التسارع ±2g
    i2cWrite(QMI_CTRL3, 0x64);     // الجيرو ±1024 dps ، 500Hz
    i2cWrite(QMI_CTRL5, 0x11);     // مرشح تمرير منخفض
  }
  delay(300);

  healthy_ = true;
  calibrate();
  lastUs_ = micros();
  return true;
}

bool Gyro::calibrate() {
  if (!present_) return false;
  int32_t sum = 0;
  uint16_t cnt = 0;
  int16_t lo = 32767, hi = -32768;
  for (uint16_t i = 0; i < GYRO_CAL_SAMPLES; i++) {
    int16_t raw;
    if (readZ(raw)) {
      sum += raw;
      cnt++;
      if (raw < lo) lo = raw;
      if (raw > hi) hi = raw;
    }
    delay(2);
    wdt_reset();
  }
  lastUs_ = micros();
  if (cnt < 20) return false;
  if ((int32_t)hi - (int32_t)lo > 400) return false;   // الروبوت يتحرك (>12°/ث): نرفض المعايرة
  bias_ = (float)sum / (float)cnt;
  yaw_ = 0;
  rate_ = 0;
  return true;
}

void Gyro::update(uint32_t nowUs, bool stationary) {
  if (!present_) return;
  if ((uint32_t)(nowUs - lastUs_) < GYRO_PERIOD_US) return;

  int16_t rawI;
  if (!readZ(rawI)) {
    if (errs_ < 255) errs_++;
    if (errs_ >= 20) healthy_ = false;
    lastUs_ = nowUs;
    return;
  }
  errs_ = 0;
  healthy_ = true;

  float dt = (float)(nowUs - lastUs_) * 1e-6f;
  lastUs_ = nowUs;
  if (dt > 0.1f) return;                                // فجوة كبيرة: لا نكامل عبرها

  float raw = (float)rawI;
  float r = -(raw - bias_) / g_lsb * (float)GYRO_SIGN;
  if (r > GYRO_MAX_DPS || r < -GYRO_MAX_DPS) return;    // قراءة شاذة (ضجيج المحركات)

  if (stationary) {
    float a = r < 0 ? -r : r;
    if (a < 3.0f) bias_ += (raw - bias_) * (1.0f / 256.0f);   // تتبّع انحراف الصفر ببطء
    if (a < GYRO_STILL_DPS) r = 0;                      // ساكن: لا انجراف
  }
  rate_ = r;
  yaw_ += r * dt;
}
