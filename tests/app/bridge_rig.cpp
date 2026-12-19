// bridge_rig.cpp — يغلّف bridge_core.h الحقيقي (نفس الملف الذي يُرفع إلى ESP32) في مكتبة مشتركة يستدعيها بايثون عبر ctypes.
// يحاكي ما تحت الجسر فقط: UART (مع سعة FIFO حقيقية 127 بايت تُفرَّغ بسرعة 9600 باود) ، وقفل std::mutex، وعدد المتصلين.
// الاستدعاءات: خيط الحلقة (feed / take / pump / set_time) وخيوط HTTP (api) تعمل بتزامن حقيقي كما على ESP32.
#include "bridge_core.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace {
struct RigHal : nb::BridgeHal {
  std::mutex mu;
  std::atomic<uint32_t> now{0};
  std::atomic<int> sta{1};
  std::atomic<unsigned> ledFlips{0};
  std::deque<uint8_t> rx;        // من الأردوينو إلى ESP32 (خيط الحلقة فقط)
  std::vector<uint8_t> tx;       // من ESP32 إلى الأردوينو (خيط الحلقة فقط)
  double fifo = 0;               // بايتات ما زالت في FIFO الإرسال
  uint32_t fifoT = 0;
  bool lastLed = false;

  void drain(uint32_t t) {       // FIFO يُفرَّغ بمعدل 960 بايت/ثانية (9600 باود، 10 بت للبايت)
    if (t > fifoT) { fifo -= (t - fifoT) * 0.96; if (fifo < 0) fifo = 0; }
    fifoT = t;
  }
  uint32_t millis() override { return now.load(); }
  int uartAvailable() override { return (int)rx.size(); }
  int uartRead() override { if (rx.empty()) return -1; int c = rx.front(); rx.pop_front(); return c; }
  int uartCanWrite() override { int f = 127 - (int)fifo; return f < 0 ? 0 : f; }
  void uartWrite(const char* b, size_t n) override {
    for (size_t i = 0; i < n; i++) tx.push_back((uint8_t)b[i]);
    fifo += (double)n;
  }
  int stations() override { return sta.load(); }
  void led(bool h) override { if (h != lastLed) { lastLed = h; ledFlips++; } }
  void lock() override { mu.lock(); }
  void unlock() override { mu.unlock(); }
};
struct Rig {
  RigHal hal;
  nb::Bridge br;
  Rig() : br(hal) {}
};
}  // namespace

extern "C" {
void*    rig_new() { return new Rig(); }
void     rig_free(void* p) { delete (Rig*)p; }
void     rig_set_time(void* p, uint32_t ms) { Rig* r = (Rig*)p; r->hal.now = ms; r->hal.drain(ms); }
void     rig_stations(void* p, int n) { ((Rig*)p)->hal.sta = n; }
void     rig_feed(void* p, const uint8_t* b, int n) { Rig* r = (Rig*)p; for (int i = 0; i < n; i++) r->hal.rx.push_back(b[i]); }
int      rig_take(void* p, uint8_t* out, int max) {
  Rig* r = (Rig*)p; int n = (int)r->hal.tx.size(); if (n > max) n = max;
  for (int i = 0; i < n; i++) out[i] = r->hal.tx[i];
  r->hal.tx.erase(r->hal.tx.begin(), r->hal.tx.begin() + n);
  return n;
}
void     rig_pump(void* p) { ((Rig*)p)->br.pump(); }
int      rig_api(void* p, const char* body, int n, uint32_t since, char* out, int outMax) {
  return (int)((Rig*)p)->br.api(body, (size_t)n, since, out, (size_t)outMax);
}
unsigned rig_stops(void* p) { return ((Rig*)p)->br.stops(); }
unsigned rig_txdropped(void* p) { return ((Rig*)p)->br.txDropped(); }
int      rig_link_active(void* p) { return ((Rig*)p)->br.linkActive() ? 1 : 0; }
}
