/*
 * Protocol — لغة الأوامر بين التطبيق (عبر جسر ESP32) والأردوينو.
 *
 *  • الوارد: إطار JSON مسطّح بلا تداخل {"H":"رقم","N":أمر,"D1":..,"D2":..,"D3":..,"D4":..,"T":..}
 *    وأي إطار لا يبدأ بـ {" يُتجاهل بصمت. أوامر التطبيق القديم أُزيلت في الإصدار 2.2 (تُرد بـ err3).
 *  • الصادر: إطارات {...} نظيفة فقط ، لأن جسر ESP32 يلصق أي نص غريب في بداية الرد التالي.
 *      ردود:    {H_ok}  {H_err<رمز>}  {H_pong}  {H_<رقم>}
 *      حالة:    {"m":..,"d":..,"v":..,"y":..,"s":..,"p":..,"f":..,"a":..,"b":..,"g":..,"h":..}
 *      معلومات: {"H":"..","I":"NASSAR_CAR","V":"2.3.0","W":5,"G":1,"U":1,"X":0}
 *      نقطة مسح: {"A":زاوية,"C":سم}
 *  • الإرسال عبر طابور حلقي لا يحجب الحلقة الرئيسية أبدًا ؛ إن امتلأ يُسقط الإطار كاملًا ويعدّ الإسقاط.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <Arduino.h>
#include "Config.h"
#include "Robot.h"

class Protocol {
public:
  void begin();
  void update(uint32_t now);          // استقبال + تنفيذ + إرسال الحالة الدورية + تفريغ الطابور

  // ردود. h فارغ أو null = لا رد (الأمر وصل بلا H)
  void ok(const char *h);
  void err(const char *h, uint8_t code);
  void done(const char *h, uint8_t code);      // code=0 → ok وإلا err
  void word(const char *h, const char *w);
  void num(const char *h, int32_t v);

  void scanPoint(int16_t angle, uint16_t cm);
  void bootFrame(uint8_t resetFlags);        // {"B":<MCUSR>} مرة واحدة عند الإقلاع: التطبيق يعرف أن الأردوينو أعاد التشغيل
  void sendTelemetry();
  void sendInfo(const char *h);

  uint8_t dropped() const { return drops_; }

private:
  void pollRx_();
  void send_(const char *b, uint8_t n, bool lowPriority);
  void drain_();

  char     rx_[RX_FRAME_MAX + 1];
  uint8_t  rxn_ = 0;
  bool     inFrame_ = false;

  uint8_t  q_[TXQ_SIZE];
  uint8_t  qHead_ = 0, qTail_ = 0, qCount_ = 0;
  uint8_t  drops_ = 0;
  uint32_t lastTelem_ = 0;
};

extern Protocol protocol;

#endif
