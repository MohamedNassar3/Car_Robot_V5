/*
 * stream_core.h — إطار كاميرا واحد لعدة مشاهدين (التطبيق ومتصفح أو أكثر في الوقت نفسه).
 *
 *  كان البث حلقة لا تنتهي داخل خيط خادم الويب نفسه ، فيخدم مشاهدًا واحدًا فقط وينتظر الثاني حتى يغادر الأول.
 *  الآن لكل مشاهد خيطه (stream_glue.cpp) ، وهذا الملف يتقاسم به الجميع الإطارات:
 *    • من يحتاج إطارًا ولا يجد أحدث من آخر ما أرسله يلتقطه من الكاميرا وينشره ؛ والبقية يأخذون النسخة نفسها.
 *      فلا تنقسم سرعة الكاميرا بين المشاهدين ، ولا حاجة إلى خيط التقاط يعمل بلا مشاهد.
 *    • كل مشاهد يمسك خانته (refs) ما دام يرسلها: هاتف بطيء لا يوقف السريع ، ولا يُكتب فوق إطار يُرسل.
 *
 *  C++ صِرف (بلا Arduino ولا ESP-IDF) فيُختبر على الكمبيوتر بخيوط حقيقية (tests/stream).
 *
 *  القفل: reuse() و beginWrite() و publish() و drop() تحت قفل الكاميرا الواحد (يمسكه المستدعي) ؛
 *         release() من أي خيط بلا قفل.
 */
#ifndef NASSAR_STREAM_CORE_H
#define NASSAR_STREAM_CORE_H

#include <stddef.h>
#include <stdint.h>

namespace ns {

// SLOTS = أقصى عدد للمشاهدين: من يكتب لا يمسك خانة ، فيبقى له دائمًا خانة حرّة واحدة على الأقل
template <int SLOTS>
class FrameHub {
 public:
  struct Slot {
    uint8_t* buf;     // المستدعي يحجزها ويكبّرها (بعد beginWrite فقط: لا أحد يقرؤها حينها)
    size_t   cap;
    size_t   len;
    uint32_t seq;     // رقم الإطار ، 0 = لا إطار
    uint32_t at;      // وقت التقاطه (مللي ثانية)
    int      refs;    // كم مشاهدًا يرسله الآن
  };

  FrameHub() : newest_(-1), seq_(0) {
    for (int i = 0; i < SLOTS; i++) s_[i] = Slot();
  }

  // أحدث إطار إن كان أحدث من آخر ما أخذه هذا المشاهد ولم يمضِ عليه أكثر من maxAgeMs. يُرجع الخانة ممسوكة ، أو -1
  int reuse(uint32_t lastSeq, uint32_t now, uint32_t maxAgeMs) {
    if (newest_ < 0) return -1;
    Slot& s = s_[newest_];
    if (s.seq == lastSeq || (uint32_t)(now - s.at) > maxAgeMs) return -1;
    hold_(s);
    return newest_;
  }

  // خانة لا يرسلها أحد لكتابة إطار جديد فيها ، أو -1
  int beginWrite() {
    int pick = -1;
    for (int i = 0; i < SLOTS; i++) {
      if (__atomic_load_n(&s_[i].refs, __ATOMIC_ACQUIRE) != 0) continue;
      pick = i;
      if (i != newest_) break;                         // نفضّل إبقاء الأحدث متاحًا إلى أن ننشر التالي
    }
    if (pick >= 0) {
      s_[pick].seq = 0;
      if (pick == newest_) newest_ = -1;
    }
    return pick;
  }

  // اكتمل الإطار في الخانة: يصير الأحدث ، ويُرجع ممسوكًا لمن التقطه
  void publish(int i, size_t len, uint32_t now) {
    Slot& s = s_[i];
    s.len = len;
    s.at = now;
    if (++seq_ == 0) seq_ = 1;                         // 0 محجوز لـ «لا إطار»
    s.seq = seq_;
    newest_ = i;
    hold_(s);
  }

  // انتهى المشاهد من إرسال الخانة (من أي خيط)
  void release(int i) { __atomic_fetch_sub(&s_[i].refs, 1, __ATOMIC_RELEASE); }

  // لا مشاهدين: ينسى الإطار الأخير ويعيد مخازن الخانات الحرّة واحدًا واحدًا ليحرّرها المستدعي (nullptr = انتهت)
  uint8_t* drop() {
    newest_ = -1;
    for (int i = 0; i < SLOTS; i++) {
      Slot& s = s_[i];
      if (!s.buf || __atomic_load_n(&s.refs, __ATOMIC_ACQUIRE) != 0) continue;
      uint8_t* b = s.buf;
      s = Slot();
      return b;
    }
    return nullptr;
  }

  Slot&    slot(int i) { return s_[i]; }
  uint32_t frames() const { return seq_; }

 private:
  static void hold_(Slot& s) { __atomic_fetch_add(&s.refs, 1, __ATOMIC_ACQUIRE); }

  Slot     s_[SLOTS];
  int      newest_;
  uint32_t seq_;
};

// عدّاد المشاهدين بحدّ أقصى (من أي خيط). المتصفحات لا تأخذ المقعد الأخير: من يقود لا يبقى بلا فيديو لأنها سبقته.
// وتُعدّ وحدها ، فوجود التطبيق لا ينقص من نصيبها (حدّ 3 = متصفحان + التطبيق أيًّا كان السابق)
class Seats {
 public:
  explicit Seats(int max) : max_(max), n_(0) {}
  bool take(bool app) {
    const int one = app ? 1 : 1 + WEB;
    int n = __atomic_load_n(&n_, __ATOMIC_RELAXED);
    while (total(n) < max_ && (app || max_ < 2 || n / WEB < max_ - 1))
      if (__atomic_compare_exchange_n(&n_, &n, n + one, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return true;
    return false;
  }
  int  leave(bool app) { return total(__atomic_sub_fetch(&n_, app ? 1 : 1 + WEB, __ATOMIC_ACQ_REL)); }   // يُرجع من بقي
  int  count() const { return total(__atomic_load_n(&n_, __ATOMIC_ACQUIRE)); }
  void limit(int max) { max_ = max; }                                       // قبل أول مشاهد فقط

 private:
  enum { WEB = 256 };                                                       // n_ = كل المشاهدين + المتصفحات × 256
  static int total(int n) { return n % WEB; }
  int max_;
  int n_;
};

}  // namespace ns

#endif
