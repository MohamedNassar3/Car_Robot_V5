"""
فحص «تسرّب اللغة»: يمرّ على كل شاشات الصفحة وحالاتها ويجمع كل نص ظاهر وكل سمات الوصول (aria-label / title / alt / placeholder)
ثم يبحث عن كلمات لاتينية في الوضع العربي (وعن حروف عربية في الوضع الإنجليزي) خارج قائمة مسموح بها (أسماء تقنية).
الاستعمال:  UI_LANG=ar python3 leak_audit.py     أو     UI_LANG=en python3 leak_audit.py
"""
import re
from e2e_lib import *

LATIN = re.compile(r'[A-Za-z][A-Za-z0-9_]+')
ARAB = re.compile('[؀-ۿݐ-ݿﭐ-﷿ﹰ-﻿]')

# كلمات تقنية أو أسماء علم تبقى لاتينية في الوضع العربي (والقراءة التشخيصية .diag مستثناة: ثابتة بالإنجليزية عن قصد)
ALLOW_LATIN = {'NASSAR_CAR_V2', 'YAYA_SENO', 'Wi', 'Fi', 'Cam', 'Esc', 'WASD', 'Language', 'English', 'RB', 'LB', 'V'}

COLLECT = """() => {
  const out = [];
  const vis = e => { for (let p = e; p && p !== document.documentElement; p = p.parentElement) { const cs = getComputedStyle(p); if (cs.display === 'none' || cs.visibility === 'hidden' || p.hidden) return false; } return true; };
  const name = p => p.id ? '#' + p.id : (p.className && String(p.className).trim()) ? '.' + String(p.className).trim().split(' ')[0] : p.tagName;
  const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  for (let n = w.nextNode(); n; n = w.nextNode()) {
    const t = n.nodeValue.trim(); if (!t) continue;
    const p = n.parentElement; if (!p || p.closest('script,style')) continue;
    out.push({k: 'text', t: t, v: vis(p), where: name(p)});
  }
  for (const e of document.querySelectorAll('[aria-label],[title],[alt],[placeholder]')) {
    for (const a of ['aria-label', 'title', 'alt', 'placeholder']) {
      const t = e.getAttribute(a); if (t) out.push({k: a, t: t, v: vis(e), where: name(e)});
    }
  }
  return out;
}"""

seen = {}


def harvest(page, state, js=None):
    """يجمع نصوص الصفحة الآن. إن أُعطي js فيُنفَّذ ثم يجمع في الاستدعاء نفسه (حتى لا يعيد القياس عن بُعد تغيير الحالة)."""
    if js:
        rows = page.evaluate("() => { " + js + "; return (" + COLLECT + ")(); }")
    else:
        rows = page.evaluate(COLLECT)
    for r in rows:
        seen.setdefault((r['k'], r['t']), (state, r['where'], r['v']))


def bad_items():
    bad = []
    for (k, t), (state, where, v) in seen.items():
        if t.startswith('PIG CAM') or 'head=' in t:        # كتابة داخل صورة الكاميرا الافتراضية في الاختبار
            continue
        if LANG == 'ar':
            words = [w for w in LATIN.findall(t) if w not in ALLOW_LATIN]
            if words and where != '.diag':
                bad.append((state, where, k, t, words))
        else:
            if ARAB.search(t) and t not in ('Language / اللغة', 'العربية'):
                bad.append((state, where, k, t, ['<arabic>']))
    return bad


if __name__ == '__main__':
    with Env() as e:
        page = e.page
        N = 'window.__nassar'
        # 1) شاشة الاتصال الأولى وشاشة التعليمات (الروبوت لا يردّ)
        e.web.drop_api = True
        page.goto(e.url()); page.wait_for_selector('#boot', state='visible'); page.wait_for_timeout(600)
        harvest(page, 'boot')
        page.wait_for_function("!document.getElementById('bootHelp').hidden", timeout=9000); page.wait_for_timeout(300)
        harvest(page, 'boot-help')
        e.web.drop_api = False
        page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(1500)
        harvest(page, 'main')
        # 2) الرادار (مع مسح فعلي) ، الأوضاع (كل وضع) ، الضبط
        page.click('#tabs button[data-tab=radar]'); page.wait_for_timeout(500); harvest(page, 'radar')
        page.click('#rGo'); page.wait_for_timeout(1500); harvest(page, 'radar-scanning')
        page.wait_for_function("!window.__nassar.Radar.busy", timeout=60000); page.wait_for_timeout(600); harvest(page, 'radar-done')
        page.click('#shRadar .x'); page.wait_for_timeout(400)
        page.click('#tabs button[data-tab=modes]'); page.wait_for_timeout(500); harvest(page, 'modes')
        n_modes = page.evaluate("document.querySelectorAll('#shModes .mrow').length")
        check('أزرار الأوضاع الستة موجودة', n_modes == 6, n_modes)
        for m in range(6):
            page.evaluate("(m) => document.querySelectorAll('#shModes .mrow')[m].click()", m)
            page.wait_for_timeout(500); harvest(page, 'mode%d' % m)
        page.evaluate("document.querySelectorAll('#shModes .mrow')[1].click()"); page.wait_for_timeout(400)
        page.click('#shModes .x'); page.wait_for_timeout(400)
        page.click('#tabs button[data-tab=set]'); page.wait_for_timeout(1800); harvest(page, 'settings')
        page.evaluate("(() => { const b = document.querySelector('#setBody'); b.scrollTop = b.scrollHeight; })()"); page.wait_for_timeout(300)
        harvest(page, 'settings-bottom')
        page.click('#shSet .x'); page.wait_for_timeout(400)
        # 3) التنبيهات: كل واحد يُعرض ويُجمع في الاستدعاء نفسه
        harvest(page, 'alert-nofw', N + ".INFO.noFw = true; " + N + ".UI.alerts()")
        harvest(page, 'alert-lift', N + ".INFO.noFw = false; " + N + ".T.f = 1 | 8 | 16; " + N + ".UI.alerts()")
        harvest(page, 'alert-batt', N + ".T.f = 2 | 8 | 16; " + N + ".UI.alerts()")
        harvest(page, 'alert-guard', N + ".T.f = 4 | 8 | 16; " + N + ".UI.alerts()")
        page.wait_for_timeout(1200)
        # 4) أخطاء الأوامر: نقرأ رسالة كل رمز عبر دالة الترجمة نفسها التي يستعملها التطبيق
        errs = page.evaluate("(() => { const o = []; for (let c = 1; c <= 6; c++) o.push(window.__nassar.tr('err.' + c)); o.push(window.__nassar.tr('err.timeout')); o.push(window.__nassar.tr('err.n', 7)); return o; })()")
        for t in errs:
            seen.setdefault(('err', t), ('errors', 'tr', True))
        # 5) الفيديو: إيقاف من الأيقونة ثم إعادة التشغيل
        page.click('#btnVideo'); page.wait_for_timeout(500); harvest(page, 'video-off')
        page.click('#btnVideo'); page.wait_for_timeout(800)
        # 6) انقطاع الاتصال
        e.web.drop_api = True
        page.wait_for_function("document.getElementById('app').dataset.conn === 'lost'", timeout=20000); page.wait_for_timeout(600)
        harvest(page, 'lost')
        e.web.drop_api = False
        page.wait_for_selector('#app[data-conn=ok]', timeout=20000)

        bad = bad_items()
        print('اللغة: %s — نصوص وسمات فريدة جُمعت: %d' % (LANG, len(seen)))
        for b in bad:
            print('  تسرّب [%s] %s %s %r ← %s' % (b[0], b[1], b[2], b[3][:70], b[4]))
        check('لا نص من اللغة الأخرى في أي شاشة أو حالة', not bad, len(bad))
        print('JS errors:', e.errors)
        check('لا أخطاء جافاسكربت', not e.errors, e.errors[:3])
    sys.exit(1 if summary() else 0)
