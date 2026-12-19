/*
 * map_glue.cpp — توصيل map_core.h بعتاد الـESP32 (ذاكرة PSRAM وقفل FreeRTOS). لا منطق هنا.
 */
#include "map_glue.h"
#include "map_core.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace
{
nm::Mapper g_map;
SemaphoreHandle_t g_mtx = NULL;
uint8_t *g_out = NULL; // صورة الخريطة للإرسال (خيط HTTP وحده يستعملها)
size_t g_outCap = 0;
bool g_ready = false;

void *bigAlloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);
}

// قيمة مفتاح في نص الاستعلام (a=1&b=2) ، أو -1
long queryNum(const char *q, const char *key)
{
    if (!q)
        return -1;
    size_t k = strlen(key);
    for (const char *p = q; *p;)
    {
        if (strncmp(p, key, k) == 0 && p[k] == '=')
            return strtol(p + k + 1, NULL, 10);
        p = strchr(p, '&');
        if (!p)
            break;
        p++;
    }
    return -1;
}
} // namespace

void mapBegin()
{
    uint16_t side = psramFound() ? 256 : 160;
    int8_t *grid = (int8_t *)bigAlloc((size_t)side * side);
    g_outCap = nm::Mapper::maxBytes(side);
    g_out = (uint8_t *)bigAlloc(g_outCap);
    g_mtx = xSemaphoreCreateMutex();
    if (!grid || !g_out || !g_mtx)
    {
        Serial.println("[map] not enough memory: map disabled");
        return;
    }
    g_map.begin(grid, side);
    g_ready = true;
    Serial.printf("[map] %ux%u cells of %u cm\n", (unsigned)side, (unsigned)side, (unsigned)nm::CELL_CM);
}

void mapOnFrame(const char *f, uint8_t n, uint32_t nowMs)
{
    if (!g_ready || n < 4 || f[1] != '"')
        return; // الردود {H_ok} لا تبدأ بـ {" : لا داعي للقفل
    xSemaphoreTake(g_mtx, portMAX_DELAY);
    g_map.feed(f, n, nowMs);
    xSemaphoreGive(g_mtx);
}

size_t mapApi(const char *query, const uint8_t **out)
{
    if (!g_ready)
        return 0;
    long since = queryNum(query, "r");
    long top = queryNum(query, "top");
    bool clr = queryNum(query, "clear") == 1;
    xSemaphoreTake(g_mtx, portMAX_DELAY);
    if (top > 0)
        g_map.setTopSpeed((uint8_t)(top > 250 ? 250 : top));
    if (clr)
        g_map.clear();
    size_t n = g_map.write(g_out, g_outCap, since < 0 ? 0xFFFFFFFFu : (uint32_t)since);
    xSemaphoreGive(g_mtx);
    *out = g_out;
    return n;
}
