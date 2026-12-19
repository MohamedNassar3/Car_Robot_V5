/*
 * bridge_glue.h — الطبقة الرفيعة التي تربط منطق الجسر (bridge_core.h) بعتاد الـESP32.
 */
#ifndef NASSAR_BRIDGE_GLUE_H
#define NASSAR_BRIDGE_GLUE_H

#include <Arduino.h>

// يُستدعى مرة واحدة من setup() قبل تشغيل الكاميرا وخادم الويب (يفتح UART نحو الأردوينو)
void bridgeBegin();

// يُستدعى بعد أن تعمل الشبكة: يجهّز مؤشّر الـLED (GPIO13)
void bridgeNetBegin();

// يُستدعى من loop() بلا توقف
void bridgeLoop();

// يُستدعى من خيط خادم HTTP لكل طلب /api/x . يُرجع طول الردّ المكتوب في out ، أو 0 إن لم يكن الجسر جاهزًا.
// viewer = الطلب من متصفح بلا مفتاح التطبيق: لا يمرّ إلا الإيقاف والقراءة (bridge_core.h: viewerAllowed)
size_t bridgeApi(const char *body, size_t bodyLen, uint32_t since, char *out, size_t outMax, bool viewer = false);
// عدد مرات الإيقاف اللطيف التلقائي (سكت التطبيق أو غادر كل المتصلين) منذ التشغيل — للتشخيص
uint32_t bridgeStops();
// عدد البايتات التي وصلت من الأردوينو منذ التشغيل — للتشخيص
uint32_t bridgeRxBytes();
// مرات إعادة تشغيل منفذ الأردوينو بسبب ربط عالق — للتشخيص
uint32_t bridgeReinits();
// ping مباشر للأردوينو قبل أن تبدأ حلقة الجسر (للطرفية عند الإقلاع): true إن ردّ
bool bridgeLinkCheck(uint32_t waitMs);

#endif
