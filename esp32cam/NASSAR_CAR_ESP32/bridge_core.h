/*
 * bridge_core.h — منطق «الجسر» بين الشبكة (HTTP) والأردوينو عبر UART.
 *
 *  هذا الملف C++ صِرف: لا يستدعي Arduino ولا ESP-IDF إطلاقًا. كل ما يلمس العتاد (UART، Wi-Fi، المؤقّت،
 *  القفل، الـLED) يمرّ عبر الواجهة BridgeHal ، ولهذا اختُبر هذا الملف بالكامل على الكمبيوتر
 *  (انظر مجلد tests) قبل وضعه على الـESP32.
 *
 *  ما يفعله:
 *   • يجمع بايتات الأردوينو في إطارات {...} سليمة (ويتجاهل أي نص غريب ويعيد المزامنة عند آخر «{»).
 *   • يحفظ آخر 32 إطارًا مرقّمة في حلقة، فيطلبها التطبيق بالرقم (لا يضيع شيء ولا يتكرر شيء).
 *   • يستقبل أوامر التطبيق، ينظّفها ويضعها في طابور إرسال، ويكتبها على UART دون أن يحجب أحدًا.
 *   • أمان: إن سكت التطبيق أكثر من LINK_TIMEOUT_MS أو غاب كل المتصلين بشبكة الروبوت STA_GONE_MS ⇒ يرسل {"N":101}:
 *     توقف القيادة اليدوية والمهام ، أما الأوضاع الذاتية (خط ، تجنّب ، متابعة ، رقص) فتكمل (الإصدار 1.2).
 *     وزر «إيقاف» في التطبيق يرسل {"N":100} الذي يوقف كل شيء ويتقدّم على أي أمر منتظر.
 *   • مؤشّر الـLED (GPIO13): يومض كل 100 مللي ثانية ما دام لا أحد متصلًا بشبكة الروبوت ، ويثبت حين يتصل جهاز.
 *   • الإصدار 1.1: أُزيل توافق التطبيق القديم للكيت (منفذ TCP 100 ونبضاته) ورسائل اختبار المصنع
 *     ({Factory} و{WA_OK}/{WA_NO} و{BT_detection}/{WA_detection}) ؛ برنامج الأردوينو NASSAR لا يستعملها.
 *   • الإصدار 1.2: الإيقاف اللطيف (N101) ، إطارات حتى 120 بايت و64 إطارًا محفوظًا (الحالة 20 مرة/ث) ، وفي سطر الترويسة
 *     عدد مرات الإيقاف التلقائي وسببه (x ، r) وسبب آخر إعادة تشغيل للوحة (e) ليعرضها التطبيق.
 *
 *  الخيوط: pump() يُستدعى من حلقة loop() فقط. أما Bridge::api() فيُستدعى من خيط HTTP.
 *  كل بنية مشتركة تُلمس داخل hal.lock()/unlock() لمدة ميكروثوانٍ ، ولا يُستدعى أي شيء يحجب أثناء القفل.
 */
#ifndef NASSAR_BRIDGE_CORE_H
#define NASSAR_BRIDGE_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

namespace nb {

// ── ثوابت ─────────────────────────────────────────────────────────────
static const uint8_t  FRAME_MAX       = 120;    // أقصى طول إطار (إطار الحالة أثناء الرقص يبلغ ~105) ؛ أوامر التطبيق أقصر بكثير
static const uint16_t TX_CAP          = 512;    // سعة طابور الإرسال بالبايت (الإطار + بايت الطول)
static const uint8_t  RX_SLOTS        = 64;     // عدد الإطارات المحفوظة للتطبيق (~3 ثوانٍ من الحالة على 20 مرة/ث)
static const uint32_t LINK_TIMEOUT_MS = 2000;   // سكوت التطبيق أكثر من هذا ⇒ إيقاف لطيف (N101)
static const uint32_t STA_GONE_MS     = 1500;   // غياب كل المتصلين هذه المدة متصلة ⇒ إيقاف لطيف (قراءة لحظية واحدة لا تكفي)
static const size_t   API_HDR_MAX     = 96;     // مساحة سطر الترويسة في ردّ API
static const char     NB_VERSION[]    = "1.4.0";   // 1.4.0: المتصفح مشاهد (api(viewer)) والتطبيق وحده يقود ؛ 1.3.0: مراقب للإطارات (خريطة وضع التجنّب) ، وإيقاف «غادر الجميع» في موعده بلا تأخير 100ms ؛ 1.2.1: لا إيقاف كاذب من حارس الاتصال

// أعلام ردّ API (الحقل "f" في سطر الترويسة)
enum : uint8_t {
  F_GAP    = 1,    // ضاعت إطارات بين مؤشّر العميل وأقدم إطار محفوظ
  F_TXFULL = 2,    // طابور الإرسال ممتلئ: أُسقط أمر أو أكثر من هذا الطلب
  F_BAD    = 4,    // احتوى الطلب على بايتات/إطارات غير صالحة (أُهملت)
  F_RESET  = 8,    // مؤشّر العميل أكبر من عدّاد الخادم (أُعيد تشغيل ESP32)
  F_MORE   = 16,   // بقيت إطارات لم تتسع في الردّ ⇒ اطلب مجددًا بسرعة
  F_VIEW   = 32    // طلب من مشاهد (متصفح بلا مفتاح التطبيق) فيه أوامر غير مسموحة: أُهملت
};

// ── 1) مجمّع الإطارات ─────────────────────────────────────────────────
//  يستقبل بايتًا بايتًا. أي «{» تبدأ إطارًا جديدًا (إعادة مزامنة). تُحذف المسافات.
//  بايت غير مطبوع داخل إطار أو إطار أطول من FRAME_MAX ⇒ يُهمل الإطار كله.
class FrameAssembler {
 public:
  FrameAssembler() : n_(0), in_(false), aborts_(0), stray_(0) { buf_[0] = 0; }

  // true عند اكتمال إطار صالح؛ يبقى متاحًا عبر frame()/len() حتى استدعاء feed التالي.
  bool feed(uint8_t c) {
    if (c == '{') {
      if (in_) aborts_++;                       // إطار سابق لم يكتمل
      n_ = 0; in_ = true; buf_[n_++] = '{';
      return false;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return false;
    if (!in_) { stray_++; return false; }
    if (c < 0x21 || c > 0x7E) { in_ = false; aborts_++; return false; }
    if (n_ >= FRAME_MAX) { in_ = false; aborts_++; return false; }
    buf_[n_++] = (char)c;
    if (c == '}') { in_ = false; buf_[n_] = 0; return true; }
    return false;
  }
  const char* frame() const { return buf_; }
  uint8_t     len()   const { return n_; }
  bool        inFrame() const { return in_; }
  uint32_t    aborts() const { return aborts_; }
  uint32_t    stray()  const { return stray_; }
  void        reset() { n_ = 0; in_ = false; }

 private:
  char     buf_[FRAME_MAX + 1];
  uint8_t  n_;
  bool     in_;
  uint32_t aborts_, stray_;
};

// ── 2) طابور الإرسال: إطارات كاملة بترتيب الوصول ───────────────────────
class TxQueue {
 public:
  TxQueue() : head_(0), tail_(0), used_(0), dropped_(0) {}
  void     clear()        { head_ = tail_ = used_ = 0; }
  bool     empty()  const { return used_ == 0; }
  uint16_t used()   const { return used_; }
  uint32_t dropped() const { return dropped_; }

  bool push(const char* f, uint8_t len) {
    if (len == 0 || len > FRAME_MAX) return false;
    if ((uint16_t)(used_ + 1 + len) > TX_CAP) { dropped_++; return false; }
    put_((uint8_t)len);
    for (uint8_t i = 0; i < len; i++) put_((uint8_t)f[i]);
    return true;
  }
  // يسحب الإطار التالي إن كان طوله ≤ maxLen. يُعيد الطول، أو 0 إن لم يوجد/لم يتسع.
  uint8_t popIfFits(char* out, uint8_t maxLen) {
    if (used_ == 0) return 0;
    uint8_t len = buf_[tail_];
    if (len > maxLen) return 0;
    tail_ = (uint16_t)((tail_ + 1) % TX_CAP);
    for (uint8_t i = 0; i < len; i++) { out[i] = (char)buf_[tail_]; tail_ = (uint16_t)((tail_ + 1) % TX_CAP); }
    used_ = (uint16_t)(used_ - 1 - len);
    return len;
  }

 private:
  void put_(uint8_t b) { buf_[head_] = b; head_ = (uint16_t)((head_ + 1) % TX_CAP); used_++; }
  uint8_t  buf_[TX_CAP];
  uint16_t head_, tail_, used_;
  uint32_t dropped_;
};

// ── 3) حلقة الإطارات الواردة من الأردوينو (مرقّمة) ─────────────────────
class RxRing {
 public:
  RxRing() : seq_(0) { memset(len_, 0, sizeof(len_)); }
  uint32_t seq() const { return seq_; }

  void push(const char* f, uint8_t len) {
    if (len == 0 || len > FRAME_MAX) return;
    seq_++;
    uint8_t s = (uint8_t)((seq_ - 1) % RX_SLOTS);
    memcpy(b_[s], f, len);
    len_[s] = len;
  }

  // ينسخ الإطارات ذات الرقم > since إلى out، كل إطار يتبعه sep (إن كان sep ≠ 0).
  // lastSeq = رقم آخر إطار نُسخ (أو since إن لم يُنسخ شيء) ← هو مؤشّر الطلب التالي.
  size_t collect(uint32_t since, char* out, size_t outMax, uint32_t* lastSeq, uint8_t* flags, char sep) const {
    *flags = 0;
    if (since > seq_) { *flags |= F_RESET; since = 0; }
    uint32_t oldest = (seq_ > RX_SLOTS) ? (seq_ - RX_SLOTS + 1) : 1;
    uint32_t first  = since + 1;
    if (first < oldest) { *flags |= F_GAP; first = oldest; }
    size_t   o    = 0;
    uint32_t last = since;
    for (uint32_t n = first; n <= seq_; n++) {
      uint8_t s = (uint8_t)((n - 1) % RX_SLOTS);
      size_t need = (size_t)len_[s] + (sep ? 1 : 0);
      if (o + need > outMax) { *flags |= F_MORE; break; }
      memcpy(out + o, b_[s], len_[s]); o += len_[s];
      if (sep) out[o++] = sep;
      last = n;
    }
    *lastSeq = last;
    return o;
  }

 private:
  uint32_t seq_;
  uint8_t  len_[RX_SLOTS];
  char     b_[RX_SLOTS][FRAME_MAX];
};

// ── 4) حارس الاتصال ───────────────────────────────────────────────────
//  بعد أول touch() يصبح فعّالًا؛ إن مضى أكثر من timeout بلا touch ⇒ check() تُعيد true مرة واحدة ثم يتعطّل حتى touch التالي.
//  الفرق بإشارة (int32_t): إن جاء now أقدم من آخر touch (وقت قُرئ قبل أن يلمسه خيط HTTP) فالفرق سالب ولا إيقاف.
//  كان الطرح بلا إشارة يجعله ~49 يومًا فيُطلق إيقافًا كاذبًا (N101) أثناء اتصال سليم ، فتُلغى اللفّة والقيادة اليدوية.
class LinkGuard {
 public:
  explicit LinkGuard(uint32_t timeoutMs) : timeout_(timeoutMs), last_(0), active_(false) {}
  void touch(uint32_t now) { last_ = now; active_ = true; }
  bool check(uint32_t now) {
    if (active_ && (int32_t)(now - last_) > (int32_t)timeout_) { active_ = false; return true; }
    return false;
  }
  bool active() const { return active_; }
 private:
  uint32_t timeout_, last_;
  bool     active_;
};

// ── واجهة العتاد (يُنفّذها كود Arduino ، وكذلك المحاكي في الاختبارات) ───
struct BridgeHal {
  virtual ~BridgeHal() {}
  virtual uint32_t millis() = 0;
  virtual int      uartAvailable() = 0;          // عدد البايتات الجاهزة للقراءة من الأردوينو
  virtual int      uartRead() = 0;               // بايت أو -1
  virtual int      uartCanWrite() = 0;           // المساحة الحرة للكتابة بلا حجب
  virtual void     uartWrite(const char* b, size_t n) = 0;
  virtual int      stations() = 0;               // عدد الأجهزة المتصلة بشبكة الروبوت
  virtual void     led(bool high) = 0;           // GPIO13
  virtual void     lock() = 0;
  virtual void     unlock() = 0;
  virtual int      resetReason() { return 0; }   // سبب آخر إعادة تشغيل للوحة (esp_reset_reason) ، 0 = غير معروف
  virtual void     uartReinit() {}               // إعادة تشغيل منفذ الأردوينو (علاج ربط عالق)
};

// مراقب اختياري لكل إطار سليم من الأردوينو (الإصدار 1.3: خريطة وضع التجنّب). يُستدعى من خيط loop خارج القفل.
typedef void (*FrameTap)(const char* f, uint8_t n, uint32_t nowMs, void* ctx);

// ── 5) المحرّك ────────────────────────────────────────────────────────
class Bridge {
 public:
  void setTap(FrameTap fn, void* ctx) { tap_ = fn; tapCtx_ = ctx; }

  explicit Bridge(BridgeHal& hal, uint32_t linkTimeoutMs = LINK_TIMEOUT_MS)
    : hal_(hal), guard_(linkTimeoutMs), lastByteMs_(0), staT_(0), goneT_(0),
      stCache_(0), seen_(false), blink_(false), ledPhase_(true), stops_(0), lastStop_(0) {}

  // ═══ تُستدعى من حلقة loop() فقط ═══
  void pump() {
    uint32_t now = hal_.millis();

    // (1) طابور الإرسال ← UART (إطارات كاملة فقط وبقدر المساحة الحرة، فلا حجب أبدًا)
    int room = hal_.uartCanWrite();
    while (room > 0) {
      char    f[FRAME_MAX + 1];
      uint8_t cap = (room > (int)FRAME_MAX) ? FRAME_MAX : (uint8_t)room;
      hal_.lock();
      uint8_t n = tx_.popIfFits(f, cap);
      hal_.unlock();
      if (!n) break;
      hal_.uartWrite(f, n);
      room -= n;
      if (txSinceRx_ < 255) txSinceRx_++;
    }

    // (2) UART ← إطارات سليمة (حدّ للبايتات في كل دورة كي لا تطول)
    bool any = false;
    for (int budget = 192; budget > 0 && hal_.uartAvailable() > 0; budget--) {
      int c = hal_.uartRead();
      if (c < 0) break;
      any = true;
      rxBytes_++;
      if (ua_.feed((uint8_t)c)) onUnoFrame_(ua_.frame(), ua_.len());
    }
    if (any) { hal_.lock(); lastByteMs_ = now; hal_.unlock(); txSinceRx_ = 0; }

    // (2b) ربط عالق: أرسلنا 3 أوامر أو أكثر ولم يصل أي بايت من الأردوينو منذ 3 ثوانٍ ⇒ نعيد تشغيل المنفذ.
    //      يحدث إن أقلعت اللوحة ومفتاح الشيلد على Upload (الخط مفصول) ثم حُرّك إلى Cam.
    if (txSinceRx_ >= 3 && (uint32_t)(now - lastByteMs_) > 3000 && (uint32_t)(now - reinitMs_) > 5000) {
      reinitMs_ = now; reinits_++; txSinceRx_ = 0;
      hal_.uartReinit();
    }

    // (3) حارس الاتصال: سكت التطبيق ⇒ إيقاف لطيف. الوقت يُقرأ داخل القفل: now أعلاه قد يكون أقدم من touch()
    //     الذي سجّله خيط HTTP للتوّ
    hal_.lock();
    bool fire = guard_.check(hal_.millis());
    hal_.unlock();
    if (fire) linkStop(1);

    // (4) كل 100 مللي ثانية: عدد المتصلين + مؤشّر الـLED (يومض كل 100 مللي ثانية ما دام لا أحد متصلًا
    //     بالشبكة ، ويثبت حين يتصل جهاز — نفس سلوك البرنامج الأصلي للكيت)
    if ((uint32_t)(now - staT_) >= 100) {
      staT_ = now;
      int st = hal_.stations();
      if (st < 0) st = 0;
      stCache_ = st;
      if (st > 0) { seen_ = true; goneT_ = 0; }
      else if (seen_) {                              // غادر آخر جهاز: ننتظر STA_GONE_MS قبل الإيقاف اللطيف
        if (!goneT_) goneT_ = now ? now : 1u;      // 0 = «لم يبدأ الغياب» ؛ (now | 1) كان يؤخّر الإيقاف 100ms في نصف الحالات
        else if ((uint32_t)(now - goneT_) >= STA_GONE_MS) { linkStop(2); seen_ = false; goneT_ = 0; }
      }
      if (st > 0) {
        if (blink_) { hal_.led(false); blink_ = false; }
      } else {
        blink_ = true;
        ledPhase_ = !ledPhase_;
        hal_.led(!ledPhase_);
      }
    }
  }

  // إيقاف لطيف عند انقطاع الهاتف: {"N":101} بعد الأوامر المنتظرة (فلا يضيع «إيقاف» أرسله التطبيق قبل انقطاعه).
  // reason: 1 سكت التطبيق LINK_TIMEOUT_MS ، 2 غادر كل المتصلين شبكة الروبوت
  void linkStop(uint8_t reason) {
    hal_.lock();
    if (!tx_.push("{\"N\":101}", 9)) { tx_.clear(); tx_.push("{\"N\":101}", 9); }   // الطابور ممتلئ: أوامر قديمة جدًا
    stops_++;
    lastStop_ = reason;
    hal_.unlock();
  }

  // ═══ آمنة الاستدعاء من أي خيط ═══

  // أمر واحد كامل من التطبيق. يُرجع أعلام (F_BAD / F_TXFULL) أو 0.
  uint8_t queueCommand(const char* f, uint8_t n) {
    if (n < 5 || f[1] != '"') return F_BAD;            // كل أوامر الروبوت تبدأ بـ {"
    bool stop = isStopFrame(f, n);
    uint8_t fl = 0;
    hal_.lock();
    if (stop) tx_.clear();                              // الإيقاف يتقدّم على أي أوامر متراكمة
    if (!tx_.push(f, n)) fl |= F_TXFULL;
    hal_.unlock();
    return fl;
  }

  // ينسخ الإطارات الجديدة (رقمها > since). sep هو الفاصل بعد كل إطار (0 = بلا فاصل).
  size_t readFrames(uint32_t since, char* out, size_t outMax, uint32_t* lastSeq, uint8_t* flags, char sep) {
    hal_.lock();
    size_t m = rx_.collect(since, out, outMax, lastSeq, flags, sep);
    hal_.unlock();
    return m;
  }
  uint32_t rxSeq() { hal_.lock(); uint32_t s = rx_.seq(); hal_.unlock(); return s; }

  // طلب HTTP واحد: body = إطارات الأوامر (قد يكون فارغًا) ، since = مؤشّر العميل.
  // الردّ: سطر ترويسة JSON ثم الإطارات الجديدة (كل إطار في سطر). يُرجع طول الردّ (≥ سطر الترويسة).
  // viewer: الطلب من متصفح بلا مفتاح التطبيق ← لا يمرّ إلا viewerAllowed() (إيقاف وقراءة) ، ولا يجدّد حارس الاتصال:
  //         فإن غاب التطبيق توقف الروبوت كالعادة ولو بقي متصفح يشاهد.
  size_t api(const char* body, size_t n, uint32_t since, char* out, size_t outMax, bool viewer = false) {
    if (outMax < API_HDR_MAX + FRAME_MAX + 2) return 0;
    uint8_t  flags = 0;
    FrameAssembler as;
    for (size_t i = 0; i < n; i++) {
      if (!as.feed((uint8_t)body[i])) continue;
      if (viewer && !viewerAllowed(as.frame(), as.len())) flags |= F_VIEW;
      else flags |= queueCommand(as.frame(), as.len());
    }
    if (as.aborts() || as.stray() || as.inFrame()) flags |= F_BAD;

    uint32_t last = 0, age, stops;
    uint8_t  cf = 0, why;
    hal_.lock();
    uint32_t now = hal_.millis();                    // داخل القفل: لا يسبق lastByteMs_ الذي كتبه خيط loop (وإلا صار العمر 65535)
    if (!viewer) guard_.touch(now);
    size_t m = rx_.collect(since, out + API_HDR_MAX, outMax - API_HDR_MAX, &last, &cf, '\n');
    age = (uint32_t)(now - lastByteMs_);
    stops = stops_;
    why = lastStop_;
    hal_.unlock();
    if (age > 65535UL) age = 65535UL;
    flags |= cf;

    // x = عدد مرات الإيقاف التلقائي منذ تشغيل اللوحة ، r = سبب آخرها ؛ وفي أول طلب (أو بعد إعادة تشغيل اللوحة):
    // e = سبب إعادة تشغيلها (9 = انخفاض الجهد) و v = نسخة الجسر
    int h;
    if (since == 0 || (cf & F_RESET))
      h = snprintf(out, API_HDR_MAX, "{\"q\":%lu,\"f\":%u,\"a\":%lu,\"x\":%lu,\"r\":%u,\"e\":%d,\"v\":\"%s\"}\n",
                   (unsigned long)last, (unsigned)flags, (unsigned long)age, (unsigned long)stops, (unsigned)why,
                   hal_.resetReason(), NB_VERSION);
    else
      h = snprintf(out, API_HDR_MAX, "{\"q\":%lu,\"f\":%u,\"a\":%lu,\"x\":%lu,\"r\":%u}\n",
                   (unsigned long)last, (unsigned)flags, (unsigned long)age, (unsigned long)stops, (unsigned)why);
    if (h < 0 || (size_t)h >= API_HDR_MAX) return 0;
    memmove(out + h, out + API_HDR_MAX, m);
    return (size_t)h + m;
  }

  // ═══ معلومات / تشخيص ═══
  int      stationsCached() const { return stCache_; }
  uint32_t stops() const { return stops_; }
  uint32_t rxBytes() const { return rxBytes_; }      // كل البايتات التي وصلت من الأردوينو (للتشخيص)
  uint32_t reinits() const { return reinits_; }      // مرات إعادة تشغيل المنفذ بسبب ربط عالق (للتشخيص)
  uint32_t txDropped() { hal_.lock(); uint32_t d = tx_.dropped(); hal_.unlock(); return d; }
  bool     linkActive() { hal_.lock(); bool a = guard_.active(); hal_.unlock(); return a; }

  // ما يُسمح به للمشاهد: إيقاف (100) ، إيقاف لطيف (101) ، حالة فورية (19) ، معلومات/فحص اتصال (12). لا شيء يحرّك أو يغيّر الإعدادات.
  // فحص صارم للإطار كله (لا بحث عن "N"): المفاتيح H (حروف وأرقام) و N (مرة واحدة بالضبط) و D1 (مع 12 فقط) ولا غيرها ،
  // فلا يمرّ مثلًا {"N":19,"N":10,"D1":200} الذي قد يقرأ الأردوينو آخر N فيه.
  static bool viewerAllowed(const char* f, uint8_t n) {
    if (n < 2 || f[0] != '{' || f[n - 1] != '}') return false;
    const uint8_t end = (uint8_t)(n - 1);
    long cmd = -1;
    int nN = 0;
    bool d1 = false;
    uint8_t i = 1;
    while (i < end) {
      if (f[i] != '"') return false;
      const uint8_t k0 = ++i;
      while (i < end && f[i] != '"') i++;
      if (i >= end) return false;
      const uint8_t kl = (uint8_t)(i - k0);
      if (++i >= end || f[i] != ':') return false;
      if (++i >= end) return false;
      if (f[i] == '"') {                                   // قيمة نصية: للمفتاح H فقط ، حروف وأرقام
        if (!(kl == 1 && f[k0] == 'H')) return false;
        i++;
        while (i < end && f[i] != '"') {
          const char c = f[i];
          if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
          i++;
        }
        if (i >= end) return false;
        i++;
      } else {                                             // قيمة رقمية
        const bool neg = f[i] == '-';
        if (neg) i++;
        long v = 0;
        uint8_t digits = 0;
        while (i < end && f[i] >= '0' && f[i] <= '9' && digits < 7) { v = v * 10 + (f[i] - '0'); i++; digits++; }
        if (!digits) return false;
        if (kl == 1 && f[k0] == 'N') { cmd = neg ? -v : v; nN++; }
        else if (kl == 2 && f[k0] == 'D' && f[k0 + 1] == '1') d1 = true;
        else return false;
      }
      if (i == end) break;
      if (f[i] != ',') return false;
      i++;
    }
    if (nN != 1 || (d1 && cmd != 12)) return false;
    return cmd == 100 || cmd == 101 || cmd == 19 || cmd == 12;
  }

  // هل الإطار أمر «إيقاف الكل» {"N":100 ...}؟
  static bool isStopFrame(const char* f, uint8_t n) {
    static const char key[] = "\"N\":100";
    const uint8_t kl = (uint8_t)(sizeof(key) - 1);
    for (uint8_t i = 1; (uint8_t)(i + kl) < n; i++) {
      if (f[i - 1] != '{' && f[i - 1] != ',') continue;
      if (memcmp(f + i, key, kl) != 0) continue;
      char nx = f[i + kl];
      if (nx == ',' || nx == '}') return true;
    }
    return false;
  }

 private:
  // إطار سليم قادم من الأردوينو ← حلقة الإطارات التي يقرؤها التطبيق
  void onUnoFrame_(const char* f, uint8_t n) {
    hal_.lock();
    rx_.push(f, n);
    hal_.unlock();
    if (tap_) tap_(f, n, hal_.millis(), tapCtx_);
  }

  BridgeHal&     hal_;
  TxQueue        tx_;
  RxRing         rx_;
  LinkGuard      guard_;
  FrameAssembler ua_;                 // يخدم خيط loop فقط
  uint32_t       lastByteMs_;
  uint32_t       staT_, goneT_;
  int            stCache_;
  bool           seen_;                // اتصل جهاز واحد على الأقل منذ آخر إيقاف بسبب الغياب
  bool           blink_, ledPhase_;
  uint32_t       stops_;
  uint8_t        lastStop_;
  uint32_t       rxBytes_ = 0;
  uint32_t       reinitMs_ = 0, reinits_ = 0;
  uint8_t        txSinceRx_ = 0;      // أوامر كُتبت للأردوينو منذ آخر بايت وصل منه
  FrameTap       tap_ = nullptr;
  void*          tapCtx_ = nullptr;
};

}  // namespace nb

#endif  // NASSAR_BRIDGE_CORE_H
