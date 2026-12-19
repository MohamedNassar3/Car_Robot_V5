/*
 * map_glue.h — خريطة وضع التجنّب على الـESP32: ذاكرة الشبكة (PSRAM) ، القفل ، وواجهة HTTP.
 * المنطق كله في map_core.h (C++ صِرف).
 */
#ifndef NASSAR_MAP_GLUE_H
#define NASSAR_MAP_GLUE_H

#include <Arduino.h>

// مرة واحدة من setup() بعد bridgeBegin(): تحجز الشبكة (256×256 مربعًا = 12.8 م إن وُجدت PSRAM ، وإلا 160×160)
void mapBegin();

// كل إطار سليم من الأردوينو (يستدعيه الجسر من خيط loop)
void mapOnFrame(const char *f, uint8_t n, uint32_t nowMs);

// GET /api/map?r=<آخر rev وصل>&top=<سم/ث>&clear=1 ← صورة الخريطة الثنائية (انظر Mapper::write) في *out
// يُرجع الطول ، أو 0 إن لم تكن الخريطة جاهزة
size_t mapApi(const char *query, const uint8_t **out);

#endif
