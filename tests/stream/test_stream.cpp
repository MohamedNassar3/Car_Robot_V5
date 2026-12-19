// اختبارات تقاسم إطارات الفيديو بين المشاهدين stream_core.h (الملف نفسه الذي يُرفع إلى ESP32):
// القواعد واحدة واحدة ، ثم خيوط حقيقية تحاكي stream_glue.cpp (كاميرا واحدة ، ومشاهدون سريع وبطيء ومن يدخل ويخرج).
#include "stream_core.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <vector>

using namespace ns;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define SECTION(n) printf("[%s]\n", n)

static void test_rules() {
  SECTION("sharing rules");
  FrameHub<3> h;
  CHECK(h.reuse(0, 1000, 150) == -1);                    // لا إطار بعد
  int a = h.beginWrite(); CHECK(a >= 0);
  CHECK(h.reuse(0, 1000, 150) == -1);                    // إطار لم يكتمل لا يراه أحد
  h.publish(a, 500, 1000);
  CHECK(h.slot(a).len == 500 && h.slot(a).seq == 1 && h.slot(a).refs == 1 && h.frames() == 1);
  CHECK(h.reuse(1, 1010, 150) == -1);                    // أخذه من قبل: يلتقط غيره
  int b = h.reuse(0, 1010, 150); CHECK(b == a && h.slot(a).refs == 2);   // مشاهد ثانٍ يأخذ النسخة نفسها
  CHECK(h.reuse(0, 1151, 150) == -1);                    // قديم
  CHECK(h.reuse(0, 1150, 150) == a); h.release(a);       // على الحد
  int c = h.beginWrite(); CHECK(c >= 0 && c != a);       // لا كتابة فوق إطار يُرسل
  h.publish(c, 600, 1040);
  CHECK(h.slot(a).seq == 1 && h.slot(a).len == 500);     // من يرسل القديم لا يتأثر
  CHECK(h.reuse(1, 1050, 150) == c);
  h.release(c); h.release(c); h.release(a); h.release(a);
  CHECK(h.slot(a).refs == 0 && h.slot(c).refs == 0);
  // التفاف millis() بعد 49 يومًا
  int d = h.beginWrite(); h.publish(d, 1, 0xFFFFFFF0u); h.release(d);
  CHECK(h.reuse(0, 0x00000010u, 150) == d); h.release(d);
  CHECK(h.reuse(0, 0x00000100u, 150) == -1);
}

static void test_slots() {
  SECTION("slots");
  FrameHub<3> h;
  // مشاهدان يمسكان خانتين مختلفتين: للثالث خانة دائمًا ، ولا رابع
  int a = h.beginWrite(); h.publish(a, 1, 0);
  int b = h.beginWrite(); h.publish(b, 1, 0);
  int c = h.beginWrite(); CHECK(c >= 0 && a != b && b != c && a != c);
  h.publish(c, 1, 0);
  CHECK(h.beginWrite() == -1);
  h.release(b);
  CHECK(h.beginWrite() == b);
  // كتابة فوق الأحدث (لا خانة غيرها) تُخفيه حتى ينشر الجديد ، فلا يأخذه أحد نصف مكتوب
  FrameHub<1> one;
  int o = one.beginWrite(); one.publish(o, 1, 0); one.release(o);
  CHECK(one.beginWrite() == 0); CHECK(one.reuse(0, 0, 150) == -1);
  // خانة حرّة غير الأحدث مفضَّلة
  FrameHub<2> two;
  o = two.beginWrite(); two.publish(o, 1, 0); two.release(o);
  CHECK(two.beginWrite() != o); CHECK(two.reuse(0, 0, 150) == o);
}

static void test_drop() {
  SECTION("free the buffers when nobody watches");
  FrameHub<3> h;
  for (int i = 0; i < 3; i++) { int k = h.beginWrite(); h.slot(k).buf = (uint8_t*)malloc(8); h.slot(k).cap = 8; h.publish(k, 8, 5); if (i < 2) h.release(k); }
  int freed = 0; while (uint8_t* p = h.drop()) { free(p); freed++; }
  int held = 0, last = -1; for (int i = 0; i < 3; i++) if (h.slot(i).buf) { held++; last = i; }
  CHECK(freed >= 1 && held == 1 && h.slot(last).refs == 1);   // ما زال يُرسَل: لا يُحرَّر
  CHECK(h.reuse(0, 5, 150) == -1);                             // ولا إطار قديم يظهر للمشاهد التالي
  h.release(last);
  uint8_t* p = h.drop(); CHECK(p != nullptr); free(p);
  CHECK(h.drop() == nullptr);
  for (int i = 0; i < 3; i++) CHECK(!h.slot(i).buf && !h.slot(i).cap);
}

static void test_seats() {
  SECTION("seats");
  Seats s(3);
  CHECK(s.take(false) && s.take(false)); CHECK(!s.take(false)); CHECK(s.count() == 2);   // متصفحان ، والثالث لا
  CHECK(s.take(true)); CHECK(!s.take(true)); CHECK(s.count() == 3);                      // مكان التطبيق محفوظ
  CHECK(s.leave(true) == 2); CHECK(!s.take(false)); CHECK(s.take(true));
  CHECK(s.leave(false) == 2); CHECK(s.take(false)); CHECK(s.count() == 3);               // متصفح غادر والتطبيق يشاهد: مكانه لمتصفح آخر
  Seats a(3); CHECK(a.take(true) && a.take(false) && a.take(false)); CHECK(!a.take(false) && !a.take(true));   // التطبيق أولًا: معه متصفحان أيضًا
  Seats r(3); CHECK(r.take(true) && r.take(false) && r.take(true)); CHECK(!r.take(false));   // التطبيق يعيد الاتصال قبل أن يُلاحظ خروجه
  CHECK(r.leave(true) == 2); CHECK(r.take(false)); CHECK(!r.take(false));
  Seats t(3); t.limit(1); CHECK(t.take(false)); CHECK(!t.take(true));                     // لوحة بلا PSRAM: مشاهد واحد أيًّا كان
  Seats u(5); std::atomic<int> got(0), over(0), in(0); std::vector<std::thread> th;
  for (int k = 0; k < 8; k++) th.emplace_back([&] { for (int i = 0; i < 20000; i++) if (u.take(k & 1)) { got++; if (++in > 5) over++; --in; u.leave(k & 1); } });
  for (auto& x : th) x.join();
  CHECK(got > 0 && over == 0 && u.count() == 0);
}

// ── خيوط كما في stream_glue.cpp: قفل كاميرا ، وكاميرا تعطي إطارًا كل periodMs ، ومشاهدون بسرعات مختلفة ──
struct Cam {
  FrameHub<3> hub; std::mutex lock; std::atomic<long> grabs{0}, torn{0}, noSlot{0};
  uint32_t t0 = now();
  static uint32_t now() { return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
  int next(uint32_t last, int periodMs) {
    std::lock_guard<std::mutex> g(lock);
    int i = hub.reuse(last, now(), 150);
    if (i >= 0) return i;
    std::this_thread::sleep_for(std::chrono::milliseconds(periodMs));
    i = hub.beginWrite();
    if (i < 0) { noSlot++; return -1; }
    auto& s = hub.slot(i);
    const long g2 = ++grabs; const size_t len = 2000 + (size_t)(g2 * 37 % 3000);
    if (s.cap < len) { free(s.buf); s.buf = (uint8_t*)malloc(len + 500); s.cap = len + 500; }
    memset(s.buf, (int)(g2 & 0xFF), len);                                    // كل بايت = رقم الإطار: خلط إطارين يُكشف
    hub.publish(i, len, now());
    return i;
  }
  // يُرجع عدد ما أرسله
  long watch(int periodMs, int sendMs, int forMs) {
    uint32_t seq = 0, start = now(); long n = 0;
    while ((int)(now() - start) < forMs) {
      int i = next(seq, periodMs); if (i < 0) break;
      const auto& s = hub.slot(i);
      if (s.seq == seq) torn++;                                              // لا يتكرر الإطار للمشاهد نفسه
      seq = s.seq;
      const uint8_t v = s.buf[0]; const size_t len = s.len;
      if (sendMs) std::this_thread::sleep_for(std::chrono::milliseconds(sendMs));
      for (size_t k = 0; k < len; k++) if (s.buf[k] != v) { torn++; break; }
      if (s.seq != seq || s.len != len) torn++;                              // لم يُكتب فوقه أثناء الإرسال
      hub.release(i); n++;
    }
    return n;
  }
  void clear() { std::lock_guard<std::mutex> g(lock); while (uint8_t* b = hub.drop()) free(b); }
};

static void test_threads() {
  SECTION("real threads: fast and slow viewers share one camera");
  { // وحده ، ثم مع بطيء: السريع لا يبطؤ
    Cam c; const long alone = c.watch(10, 0, 1500);
    long fast = 0, slow = 0; const long g0 = c.grabs;
    std::thread s([&] { slow = c.watch(10, 120, 1500); });
    fast = c.watch(10, 0, 1500); s.join();
    const long grabs = c.grabs - g0;
    printf("  alone %ld frames, with a slow viewer %ld (slow %ld), camera %ld\n", alone, fast, slow, grabs);
    CHECK(fast * 100 >= alone * 80); CHECK(slow >= 8); CHECK(c.torn == 0 && c.noSlot == 0);
    c.clear();
  }
  { // مشاهدان بالسرعة نفسها: كل منهما يأخذ معظم الإطارات ، لا نصفها
    Cam c; long a = 0, b = 0;
    std::thread t([&] { a = c.watch(15, 5, 1500); });
    b = c.watch(15, 5, 1500); t.join();
    printf("  two equal viewers: %ld and %ld frames from %ld camera frames\n", a, b, (long)c.grabs);
    CHECK(a * 100 >= c.grabs * 75 && b * 100 >= c.grabs * 75); CHECK(c.torn == 0 && c.noSlot == 0);
    c.clear();
  }
  { // ضغط: ثلاثة بلا انتظار ، ومخازن تُحرَّر وتُحجز أثناء العمل
    Cam c; std::atomic<bool> stop(false); std::vector<std::thread> th;
    for (int k = 0; k < 3; k++) th.emplace_back([&, k] { while (!stop) c.watch(0, k == 2 ? 1 : 0, 40); });
    for (int k = 0; k < 40; k++) { std::this_thread::sleep_for(std::chrono::milliseconds(25)); c.clear(); }
    stop = true; for (auto& x : th) x.join();
    printf("  stress: %ld camera frames\n", (long)c.grabs);
    CHECK(c.grabs > 1000); CHECK(c.torn == 0); CHECK(c.noSlot == 0);
    for (int i = 0; i < 3; i++) CHECK(c.hub.slot(i).refs == 0);
    c.clear();
  }
}

int main() {
  test_rules(); test_slots(); test_drop(); test_seats(); test_threads();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
