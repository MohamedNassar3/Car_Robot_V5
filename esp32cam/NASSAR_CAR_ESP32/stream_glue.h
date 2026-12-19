/*
 * stream_glue.h — بث الفيديو لعدة مشاهدين معًا: خيط لكل مشاهد ، وإطار واحد من الكاميرا يتقاسمه الجميع (stream_core.h).
 */
#ifndef NASSAR_STREAM_GLUE_H
#define NASSAR_STREAM_GLUE_H

#include <stdint.h>
#include "esp_http_server.h"

// أقصى عدد للمشاهدين معًا: متصفحان ، والمكان الثالث محجوز للتطبيق ؛ لوحة بلا PSRAM: مشاهد واحد.
// الزائد يُردّ عليه 503 وصفحته تعيد المحاولة وحدها
static const int STREAM_MAX_VIEWERS = 3;

// مرة واحدة قبل تشغيل خادم الفيديو
void streamBegin();

// GET /stream (المنفذ 81): يسلّم الطلب إلى خيط المشاهد ويعود فورًا ، فيبقى الخادم حرًّا للمشاهد التالي
// app = الطلب من التطبيق (بمفتاحه)
esp_err_t streamHandler(httpd_req_t *req, bool app);

// للتشخيص: عدد المشاهدين الآن ، والإطارات الملتقطة والمرسلة منذ التشغيل
int streamViewers();
uint32_t streamCaptured();
uint32_t streamSent();

#endif
