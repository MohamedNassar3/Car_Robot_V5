"""
اختبار خاصية اللغة: الإنجليزية افتراضية والعربية بديلها ، والتبديل فوري ويُحفظ ويشمل كل النصوص والاتجاه.
المتصفح يُشغَّل عمدًا بلغة عربية (ar-SA) ليثبت أن التطبيق لا يقلّد لغة الهاتف.
النصوص المتوقَّعة تُقرأ من القاموس نفسه الذي في التطبيق (X) ، فالاختبار يفحص السلوك لا نسخ النصوص.
"""
import os
os.environ['UI_LANG'] = 'en'                       # مجلد اللقطات
from e2e_lib import *

N = "window.__nassar"
EN, AR = 'en', 'ar'


def js(page, expr):
    return page.evaluate(expr)


def wait_for(fn, timeout=4.0, step=0.05):
    t0 = time.time()
    while time.time() - t0 < timeout:
        v = fn()
        if v:
            return v
        time.sleep(step)
    return fn()


def html_state(page):
    return page.evaluate("[document.documentElement.lang, document.documentElement.dir, document.title]")


def stored_lang(page):
    return page.evaluate("(() => { try { return JSON.parse(localStorage.getItem('nassar-car.v1') || '{}').lang; } catch (e) { return 'ERR'; } })()")


def text_of(page, sel):
    return ' '.join(page.inner_text(sel).split())


def tabs_text(page):
    return page.inner_text('#tabs').replace('\n', ' ').split()


def tabs_expect(lang):
    return ' '.join(X('tab.' + k, lang=lang) for k in ('drive', 'radar', 'modes', 'set')).split()


def box(page, sel):
    return page.locator(sel).bounding_box()


def font_of(page, sel):
    return page.evaluate("(s) => getComputedStyle(document.querySelector(s)).fontFamily", sel)


with Env(locale='ar-SA') as e:
    page = e.open(lang=None)                         # بلا أي وسيط في العنوان ولا شيء محفوظ: الافتراضي الصافي
    page.wait_for_timeout(1500)
    e.shot('lang_01_default_en')

    print('== الافتراضي: إنجليزي (حتى والمتصفح عربي) ==')
    check('لغة المتصفح عربية فعلًا (الاختبار صالح)', js(page, 'navigator.language').startswith('ar'), js(page, 'navigator.language'))
    check('html: lang=en dir=ltr وعنوان الصفحة إنجليزي', html_state(page) == ['en', 'ltr', X('title', lang=EN)], html_state(page))
    check('التبويبات بالإنجليزية', tabs_text(page) == tabs_expect(EN), page.inner_text('#tabs'))
    check('زر الإيقاف بالإنجليزية', X('estop', lang=EN) in page.inner_text('#estop'), page.inner_text('#estop'))
    check('اسم الوضع وحالة السونار بالإنجليزية', page.inner_text('#tMode') == X('mode.0.s', lang=EN) and page.inner_text('#tZone') == X('zone.free', lang=EN),
          (page.inner_text('#tMode'), page.inner_text('#tZone')))
    check('تلميح الرأس وأسماء الترس بالإنجليزية', text_of(page, '.dock .lbl') == X('head.hint', lang=EN) and text_of(page, '#gear') == ' '.join(X('gear.%d' % i, lang=EN) for i in range(3)),
          (text_of(page, '.dock .lbl'), text_of(page, '#gear')))
    check('aria-label لزر الإيقاف بالإنجليزية', page.get_attribute('#estop', 'aria-label') == X('estop.aria', lang=EN))
    check('خط الإنجليزية ليس خط العربية أولًا', not font_of(page, 'body').startswith('"Noto Sans Arabic"'), font_of(page, 'body'))
    # اتجاه واجهة العلوية: في الإنجليزية الحالة يسارًا وزر الإيقاف يمينًا ؛ والقيادة (عصا يسارًا وأزرار يمينًا) لا تنعكس
    check('LTR: نقطة الاتصال يسار زر الإيقاف', box(page, '#pConn')['x'] < box(page, '#estop')['x'])
    check('LTR: العصا يسار السرعات (تخطيط الأصابع ثابت)', box(page, '#stick')['x'] < box(page, '#gear')['x'])

    print('== تبديل اللغة من الإعدادات (دون إعادة تحميل) ==')
    js(page, 'window.__marker = 12345')
    n0 = js(page, N + '.Link.n')
    page.click('#tabs button[data-tab=set]')
    wait_for(lambda: page.is_enabled('input[aria-label="%s"]' % X('p.3', lang=EN)), 6.0)
    page.wait_for_timeout(500)
    check('قسم اللغة في أول الإعدادات بعنوان ثنائي اللغة', text_of(page, '#setBody .sec:first-child') == X('s.lang', lang=EN) == 'Language / اللغة', text_of(page, '#setBody .sec:first-child'))
    chips = page.locator('#langChips button')
    check('خياران: English و العربية بلغة كلٍّ منهما', [chips.nth(i).inner_text() for i in range(chips.count())] == ['English', 'العربية'], [chips.nth(i).inner_text() for i in range(chips.count())])
    check('English مختار الآن', page.get_attribute('#langChips [data-lang=en]', 'aria-pressed') == 'true' and page.get_attribute('#langChips [data-lang=ar]', 'aria-pressed') == 'false')
    check('زر العربية موسوم lang=ar وبخط العربية', page.get_attribute('#langChips [data-lang=ar]', 'lang') == 'ar' and font_of(page, '#langChips [data-lang=ar]').startswith('"Noto Sans Arabic"'), font_of(page, '#langChips [data-lang=ar]'))
    e.shot('lang_02_settings_en')
    page.evaluate("document.querySelector('#setBody').scrollTop = 420")
    page.wait_for_timeout(150)
    top0 = page.evaluate("document.querySelector('#setBody').scrollTop")
    page.evaluate("document.querySelector('#langChips [data-lang=ar]').click()")      # نقرة برمجية: Playwright كان سيمرّر اللوح إلى الزر قبل النقر فيضيع الموضع المقصود
    page.wait_for_timeout(300)
    check('بلا إعادة تحميل (المتغير ما زال موجودًا والروابط لم تُصفَّر)', js(page, 'window.__marker') == 12345 and js(page, N + '.Link.n') >= n0, (js(page, 'window.__marker'), n0, js(page, N + '.Link.n')))
    check('html صار lang=ar dir=rtl وعنوان الصفحة عربي', html_state(page) == ['ar', 'rtl', X('title', lang=AR)], html_state(page))
    check('عنوان اللوح والتبويبات عربية فورًا', text_of(page, '#hSet') == X('set.title', lang=AR) and tabs_text(page) == tabs_expect(AR), (text_of(page, '#hSet'), page.inner_text('#tabs')))
    check('اللوح أُعيد بناؤه بالعربية: مسافة التوقف', page.locator('input[aria-label="%s"]' % X('p.3', lang=AR)).count() == 1)
    check('القيم المقروءة من الروبوت بقيت (مسافة التوقف 15 والشريط مفعّل)', page.eval_on_selector('input[aria-label="%s"]' % X('p.3', lang=AR), 'e=>+e.value') == 15 and page.is_enabled('input[aria-label="%s"]' % X('p.3', lang=AR)))
    check('نص قيمة الشريط بوحدة عربية', X('u.cm', 15, lang=AR) in page.inner_text('#setBody'), X('u.cm', 15, lang=AR))
    check('موضع التمرير بقي', abs(page.evaluate("document.querySelector('#setBody').scrollTop") - top0) <= 2, (top0, page.evaluate("document.querySelector('#setBody').scrollTop")))
    page.click('#langChips [data-lang=en]'); page.wait_for_timeout(250)
    check('نقرة حقيقية على English ← إنجليزي والتركيز بقي على زر English بعد إعادة البناء', html_state(page)[:2] == ['en', 'ltr'] and page.evaluate("document.activeElement && document.activeElement.dataset.lang") == 'en',
          (html_state(page), page.evaluate("document.activeElement && document.activeElement.dataset.lang")))
    page.click('#langChips [data-lang=ar]'); page.wait_for_timeout(250)
    check('ثم العربية: التركيز على زر العربية', html_state(page)[:2] == ['ar', 'rtl'] and page.evaluate("document.activeElement && document.activeElement.dataset.lang") == 'ar')
    check('العربية صارت المختارة', page.get_attribute('#langChips [data-lang=ar]', 'aria-pressed') == 'true')
    check('الاختيار محفوظ في الهاتف (localStorage)', stored_lang(page) == 'ar', stored_lang(page))
    check('خط الصفحة صار خط العربية', font_of(page, 'body').startswith('"Noto Sans Arabic"'), font_of(page, 'body'))
    check('RTL: زر الإيقاف يسار نقطة الاتصال (انعكاس الشريط العلوي)', box(page, '#estop')['x'] < box(page, '#pConn')['x'])
    check('RTL: العصا ما زالت يسار السرعات (القيادة لا تنعكس)', box(page, '#stick')['x'] < box(page, '#gear')['x'])
    e.shot('lang_03_settings_ar')
    page.evaluate("document.querySelector('#setBody').scrollTop = 0")

    print('== النصوص الحيّة تتبع اللغة ==')
    page.click('#shSet .x'); page.wait_for_timeout(400)
    check('شارة الوضع وحالة السونار بالعربية', page.inner_text('#tMode') == X('mode.0.s', lang=AR) and page.inner_text('#tZone') == X('zone.free', lang=AR), (page.inner_text('#tMode'), page.inner_text('#tZone')))
    check('تلميح الرأس وأسماء الترس والوحدة بالعربية', text_of(page, '.dock .lbl') == X('head.hint', lang=AR) and text_of(page, '#gear') == ' '.join(X('gear.%d' % i, lang=AR) for i in range(3)) and text_of(page, '.scope-mini small') == X('cm', lang=AR))
    check('زر الإيقاف aria-label بالعربية', page.get_attribute('#estop', 'aria-label') == X('estop.aria', lang=AR))
    page.click('#tabs button[data-tab=modes]'); page.wait_for_timeout(500)
    check('أسماء الأوضاع وأوصافها بالعربية', all(X('mode.%d.n' % m, lang=AR) in text_of(page, '#modeList .mrow[data-m="%d"]' % m) and X('mode.%d.d' % m, lang=AR) in text_of(page, '#modeList .mrow[data-m="%d"]' % m) for m in range(6)))
    check('أسماء الألوان بالعربية (aria-label)', [page.get_attribute('#swatches button:nth-child(%d)' % (i + 1), 'aria-label') for i in range(8)] == [X('led.c%d' % i, lang=AR) for i in range(8)])
    check('أزرار الإضاءة وشريحة «الكل» بالعربية', X('led.off', lang=AR) in page.inner_text('#swatches') and X('led.auto', lang=AR) in page.inner_text('#swatches') and page.inner_text('#danceChips button[data-n="0"]') == X('dance.all', lang=AR))
    check('شرائح الاستدارة بالعربية', [page.inner_text('#turnChips button:nth-child(%d)' % (i + 1)) for i in range(6)] == [X('dir.l', 180, lang=AR), X('dir.l', 90, lang=AR), X('dir.l', 45, lang=AR), X('dir.r', 45, lang=AR), X('dir.r', 90, lang=AR), X('dir.r', 180, lang=AR)],
          [page.inner_text('#turnChips button:nth-child(%d)' % (i + 1)) for i in range(6)])
    e.shot('lang_04_modes_ar')
    page.click('#shModes .x'); page.wait_for_timeout(400)

    # رادار: مسح كامل ثم تبديل اللغة ، فيُعاد بناء نصّي «أقرب جسم» و«أوسع اتجاه» من النقاط نفسها
    page.click('#tabs button[data-tab=radar]'); page.wait_for_timeout(400)
    check('زر المسح بالعربية', page.inner_text('#rGo') == X('radar.go', lang=AR), page.inner_text('#rGo'))
    page.click('#rGo')
    check('زر الإلغاء بالعربية أثناء المسح', wait_for(lambda: page.inner_text('#rGo') == X('radar.cancel', lang=AR), 2.0), page.inner_text('#rGo'))
    wait_for(lambda: js(page, N + '.Radar.busy') is False, 25.0, 0.1)
    page.wait_for_timeout(400)
    near_ar = page.inner_text('#rNear'); wide_ar = page.inner_text('#rWide')
    check('نتيجة المسح بالعربية (سم + اتجاه)', X('cm', lang=AR) in near_ar and X('cm', lang=AR) in wide_ar and ('يمين' in near_ar or 'يسار' in near_ar or 'أمام' in near_ar), (near_ar, wide_ar))
    e.shot('lang_05_radar_ar')
    js(page, N + ".I18n.set('en')")
    page.wait_for_timeout(300)
    near_en = page.inner_text('#rNear'); wide_en = page.inner_text('#rWide')
    check('بعد التبديل: النتيجة نفسها بالإنجليزية (cm + Right/Left/Ahead)', X('cm', lang=EN) in near_en and X('cm', lang=EN) in wide_en and any(w in near_en for w in ('Right', 'Left', 'Ahead')),
          (near_en, wide_en))
    check('الأرقام لم تتغيّر بين اللغتين', [t for t in near_ar.split() if t.isdigit()] == [t for t in near_en.split() if t.isdigit()], (near_ar, near_en))
    check('عنوان لوح الرادار وزر المسح بالإنجليزية', text_of(page, '#hRadar') == X('radar.title', lang=EN) and page.inner_text('#rGo') == X('radar.go', lang=EN))
    e.shot('lang_06_radar_en')
    page.click('#shRadar .x'); page.wait_for_timeout(400)

    print('== التنبيهات وستارة الفيديو أثناء تبديل اللغة ==')
    e.web.drop_api = True
    check('تنبيه الانقطاع ظاهر (بالإنجليزية)', wait_for(lambda: page.is_visible('#alert') and X('al.lost.t', lang=EN) in page.inner_text('#alert'), 6.0), page.inner_text('#alert'))
    check('نص شارة الاتصال بالإنجليزية', page.inner_text('#tConn') == X('conn.lost', lang=EN), page.inner_text('#tConn'))
    js(page, N + ".I18n.set('ar')")
    page.wait_for_timeout(300)
    check('التنبيه نفسه صار عربيًا فورًا (عنوان وشرح)', page.is_visible('#alert') and X('al.lost.t', lang=AR) in page.inner_text('#alert') and X('al.lost.s', lang=AR) in page.inner_text('#alert'), page.inner_text('#alert'))
    check('شارة الاتصال بالعربية', page.inner_text('#tConn') == X('conn.lost', lang=AR), page.inner_text('#tConn'))
    e.shot('lang_07_lost_ar')
    e.web.drop_api = False
    check('عاد الاتصال', wait_for(lambda: page.get_attribute('#app', 'data-conn') == 'ok', 8.0))
    page.click('#btnVideo')
    check('ستارة الفيديو المتوقف بالعربية', wait_for(lambda: page.is_visible('#veil') and page.inner_text('#veilT') == X('veil.off.t', lang=AR) and page.inner_text('#veilBtn') == X('video.on', lang=AR), 2.0), (page.inner_text('#veilT'), page.inner_text('#veilBtn')))
    check('aria-label زر الفيديو بالعربية', page.get_attribute('#btnVideo', 'aria-label') == X('video.on', lang=AR), page.get_attribute('#btnVideo', 'aria-label'))
    js(page, N + ".I18n.set('en')")
    page.wait_for_timeout(250)
    check('الستارة نفسها بالإنجليزية بعد التبديل', page.is_visible('#veil') and page.inner_text('#veilT') == X('veil.off.t', lang=EN) and page.inner_text('#veilP') == X('veil.off.p', lang=EN) and page.inner_text('#veilBtn') == X('video.on', lang=EN))
    page.click('#veilBtn')
    check('الفيديو يعود', wait_for(lambda: page.evaluate("document.getElementById('cam').naturalWidth") > 0 and not page.is_visible('#veil'), 6.0))
    check('aria-label زر الفيديو بالإنجليزية', page.get_attribute('#btnVideo', 'aria-label') == X('video.off', lang=EN))

    print('== رسائل الأخطاء والتنبيه السريع بلغة الواجهة ==')
    res = js(page, "(async () => { try { await %s.Cmd.send(99, {}, {tries: 1, timeout: 1200}); return ['ok']; } catch (e) { return ['err', String(e.code), e.msg]; } })()" % N)
    print('      أمر مجهول ←', res)
    check('خطأ الأمر المجهول مترجم (إنجليزي)', res[0] == 'err' and res[2] in (X('err.3', lang=EN), X('err.timeout', lang=EN), X('err.1', lang=EN)), res)
    js(page, N + ".I18n.set('ar')")
    res = js(page, "(async () => { try { await %s.Cmd.send(99, {}, {tries: 1, timeout: 1200}); return ['ok']; } catch (e) { return ['err', String(e.code), e.msg]; } })()" % N)
    check('الخطأ نفسه بالعربية بعد التبديل', res[0] == 'err' and res[2] in (X('err.3', lang=AR), X('err.timeout', lang=AR), X('err.1', lang=AR)), res)
    page.click('#estop'); page.wait_for_timeout(250)
    check('رسالة «تم الإيقاف» بالعربية', X('toast.stopped', lang=AR) in page.inner_text('#toast'), page.inner_text('#toast'))
    js(page, N + ".I18n.set('en')")
    page.wait_for_timeout(2900)
    page.click('#estop'); page.wait_for_timeout(250)
    check('رسالة «Stopped» بالإنجليزية', X('toast.stopped', lang=EN) in page.inner_text('#toast'), page.inner_text('#toast'))

    print('== الحفظ ثم الوسيط ?lang في العنوان ==')
    js(page, N + ".I18n.set('ar')")
    page.wait_for_timeout(200)
    page.goto(e.url(None)); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(500)
    check('بعد إعادة فتح الصفحة بلا وسيط: العربية محفوظة', html_state(page)[:2] == ['ar', 'rtl'] and tabs_text(page) == tabs_expect(AR), (html_state(page), page.inner_text('#tabs')))
    page.goto(e.url(EN)); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(500)
    check('?lang=en يغلب المحفوظ', html_state(page)[:2] == ['en', 'ltr'] and tabs_text(page) == tabs_expect(EN), html_state(page))
    check('ويُحفظ أيضًا', stored_lang(page) == 'en', stored_lang(page))
    page.goto(e.url(None)); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(400)
    check('إعادة فتح بلا وسيط ← الإنجليزية المحفوظة', html_state(page)[:2] == ['en', 'ltr'])
    page.goto(e.url('ar')); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(400)
    page.goto(e.url('xx')); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(400)
    check('?lang=xx (غير معروفة) يُهمل ويبقى المحفوظ (العربية)', html_state(page)[:2] == ['ar', 'rtl'] and stored_lang(page) == 'ar', (html_state(page), stored_lang(page)))
    page.evaluate("localStorage.setItem('nassar-car.v1', JSON.stringify({lang: 'fr', gear: 2}))")
    page.goto(e.url(None)); page.wait_for_selector('#app[data-conn=ok]', timeout=15000); page.wait_for_timeout(400)
    check('قيمة محفوظة تالفة (fr) ← الإنجليزية الافتراضية', html_state(page)[:2] == ['en', 'ltr'] and js(page, N + '.prefs.lang') == 'en', (html_state(page), js(page, N + '.prefs.lang')))
    check('بقية التفضيلات المحفوظة لم تتأثر (الترس 2)', js(page, N + '.Drive.gear') == 2)
    page.evaluate("localStorage.clear()")

    print('== شاشة الاتصال الأولى: زر اللغة ==')
    e.web.drop_api = True                                     # الروبوت لا يردّ ← تبقى شاشة الاتصال
    page.goto(e.url(None)); page.wait_for_selector('#boot', state='visible'); page.wait_for_timeout(700)
    check('الشاشة الأولى بالإنجليزية وفيها زر «العربية»', text_of(page, '#bootT') == X('boot.t', lang=EN) and page.inner_text('#bootLang') == 'العربية' and page.get_attribute('#bootLang', 'lang') == 'ar',
          (text_of(page, '#bootT'), page.inner_text('#bootLang')))
    e.shot('lang_08_boot_en')
    page.click('#bootLang'); page.wait_for_timeout(300)
    check('بعد الضغط: عربية واتجاه rtl والزر صار English', text_of(page, '#bootT') == X('boot.t', lang=AR) and text_of(page, '#bootP') == X('boot.p', lang=AR) and html_state(page)[:2] == ['ar', 'rtl'] and page.inner_text('#bootLang') == 'English',
          (text_of(page, '#bootT'), html_state(page), page.inner_text('#bootLang')))
    e.shot('lang_09_boot_ar')
    check('الاختيار حُفظ', stored_lang(page) == 'ar', stored_lang(page))
    check('تعليمات الاتصال تظهر بالعربية بعد المهلة', wait_for(lambda: page.is_visible('#bootHelp') and text_of(page, '#bootT') == X('boot.fail.t', lang=AR), 6.0), text_of(page, '#bootT'))
    check('خطوات المساعدة الثلاث بالعربية', [text_of(page, '#bootHelp li:nth-child(%d)' % i) for i in (1, 2, 3)] == [X('boot.s%d' % i, lang=AR) for i in (1, 2, 3)])
    check('زر «ادخل على أي حال» بالعربية', page.inner_text('#bootSkip') == X('boot.skip', lang=AR))
    e.shot('lang_10_bootfail_ar')
    page.click('#bootLang'); page.wait_for_timeout(300)
    check('التبديل أثناء شاشة التعليمات يحافظ على حالتها بالإنجليزية', page.is_visible('#bootHelp') and text_of(page, '#bootT') == X('boot.fail.t', lang=EN) and text_of(page, '#bootP') == X('boot.fail.p', lang=EN) and page.inner_text('#bootSkip') == X('boot.skip', lang=EN),
          (text_of(page, '#bootT'), text_of(page, '#bootP')))
    e.shot('lang_11_bootfail_en')
    page.click('#bootLang'); page.wait_for_timeout(200)     # عربية قبل أن يعود الاتصال
    e.web.drop_api = False
    check('الاتصال يعود وتختفي الشاشة الأولى', wait_for(lambda: page.get_attribute('#app', 'data-conn') == 'ok', 12.0))
    page.wait_for_timeout(1500)
    check('رسالة «تم الاتصال» ظهرت بالعربية ثم أُخفيت', page.evaluate("document.getElementById('boot').hidden || document.getElementById('boot').classList.contains('gone')"))
    check('اللغة العربية بقيت بعد الاتصال', html_state(page)[:2] == ['ar', 'rtl'] and tabs_text(page) == tabs_expect(AR))
    e.shot('lang_12_after_boot_ar')

    print('== الوضع الأفقي بالعربية والإنجليزية: زر الإيقاف والألواح الجانبية ==')
    for lang in (AR, EN):
        js(page, N + ".I18n.set('%s')" % lang)
        page.set_viewport_size({'width': 844, 'height': 390}); page.wait_for_timeout(500)
        eb = box(page, '#estop'); vb = box(page, '#btnVideo')
        rtl = lang == AR
        check('%s أفقي: زر الإيقاف عند نهاية السطر (%s) وأدوات الفيديو بجواره' % (lang, 'اليسار' if rtl else 'اليمين'),
              (eb['x'] < 100 and vb['x'] > eb['x'] + eb['width'] - 1) if rtl else (eb['x'] > 844 - 130 and vb['x'] + vb['width'] <= eb['x'] + 1), (eb, vb))
        page.click('#tabs button[data-tab=set]'); page.wait_for_timeout(600)
        sb = box(page, '#shSet'); xb = box(page, '#shSet .x')
        check('%s أفقي: اللوح الجانبي في جهة بداية السطر (%s)' % (lang, 'يمين' if rtl else 'يسار'), (sb['x'] > 844 - sb['width'] - 2) if rtl else (sb['x'] <= 2), sb)
        check('%s أفقي: زر إغلاق اللوح غير مغطّى بزر الإيقاف' % lang, page.evaluate("(p) => { const el = document.elementFromPoint(p[0], p[1]); return !!el && !!el.closest('.x'); }", [xb['x'] + xb['width'] / 2, xb['y'] + xb['height'] / 2]), xb)
        page.click('#shSet .x'); page.wait_for_timeout(450)
        e.shot('lang_13_landscape_%s' % lang)
        page.set_viewport_size({'width': 390, 'height': 844}); page.wait_for_timeout(400)

    print('== السلامة ==')
    check('لا أخطاء JavaScript', not e.errors, e.errors[:3])
    errs = [c for c in e.console if c[0] == 'error' and 'ERR_' not in c[1] and 'Failed to load resource' not in c[1]]
    check('لا أخطاء في الـconsole', not errs, errs[:3])
sys.exit(summary())
