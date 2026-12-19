"""
اختبار شامل لصفحة التحكم: متصفح حقيقي + الجسر الحقيقي + برنامج الأردوينو الحقيقي في المحاكي.
يتحقق من أثر كل أمر على المحركات/السيرفو الحقيقية (سجلات PWM ونبضات D10) لا من النصوص فقط.
"""
from e2e_lib import *
import re

N = "window.__nassar"

def js(page, expr):
    return page.evaluate(expr)

def wheels(e):
    st, l, r = e.rig.wheels
    return (l, r) if st else (0, 0)

def wait_for(fn, timeout=4.0, step=0.05):
    t0 = time.time()
    while time.time() - t0 < timeout:
        v = fn()
        if v:
            return v
        time.sleep(step)
    return fn()

def stick_box(page):
    b = page.locator('#stick').bounding_box()
    return b['x'] + b['width'] / 2, b['y'] + b['height'] / 2, b['width']

def stick_down(page, dx, dy):
    """يضغط على العصا ويسحبها (dx,dy) كسر من نصف القطر المفيد (0.33 من العرض)"""
    cx, cy, w = stick_box(page)
    R = w * 0.33
    page.mouse.move(cx, cy); page.mouse.down()
    page.mouse.move(cx + dx * R, cy - dy * R, steps=6)

def reset_world(e, scene=None):
    e.rig.pose[:] = [0.0, 0.0, 0.0]
    if scene:
        e.rig.scene = R.Scene(scene)

def close_sheet(page):
    if page.evaluate("document.getElementById('app').dataset.sheet"):
        page.click('#shRadar.open .x, #shModes.open .x, #shSet.open .x')
        page.wait_for_timeout(350)

with Env() as e:
    page = e.open()
    page.wait_for_timeout(1500)
    rig = e.rig

    print('== الاتصال والقراءات ==')
    check('تعرّف على برنامج NASSAR_CAR_V2', js(page, N + '.INFO.ok') and js(page, N + '.INFO.name') == 'NASSAR_CAR', js(page, 'JSON.stringify(' + N + '.INFO)'))
    check('إصدار الجسر 1.1.0', js(page, N + '.Link.ver') == '1.1.0', js(page, N + '.Link.ver'))
    check('القراءات تصل (≥3 إطارات)', js(page, N + '.T.n') >= 3, js(page, N + '.T.n'))
    check('المسافة 140 سم (الجدار الأمامي)', abs(js(page, N + '.T.d') - 140) <= 3, js(page, N + '.T.d'))
    check('البطارية ≈ 7.5 V في الشارة', re.match(r'7\.[45] V', page.inner_text('#tBatt') or '') is not None, page.inner_text('#tBatt'))
    check('حدّا الحارس من إطار الحالة (g/h) وهو ساكن: 15/20', js(page, N + '.T.g') == 15 and js(page, N + '.T.h') == 20 and js(page, N + '.G.stop') == 15 and js(page, N + '.G.slow') == 20, js(page, 'JSON.stringify(' + N + '.G)'))
    check('اسم الوضع الحالي «خمول»', page.inner_text('#tMode') == X('mode.0.s'), page.inner_text('#tMode'))
    check('شاشة الاتصال أُخفيت', page.evaluate("document.getElementById('boot').hidden || document.getElementById('boot').classList.contains('gone')"))
    check('لغة الصفحة واتجاهها (%s)' % LANG, page.evaluate("[document.documentElement.lang, document.documentElement.dir]") == [LANG, DICT['LANGS'][LANG]['dir']], page.evaluate("[document.documentElement.lang, document.documentElement.dir]"))
    check('عنوان الصفحة بلغتها', page.title() == X('title'), page.title())
    check('نصوص الهيكل بلغتها (التبويبات وزر الإيقاف)', page.inner_text('#tabs') .replace('\n', ' ').split() == ' '.join(X('tab.' + k) for k in ('drive', 'radar', 'modes', 'set')).split() and X('estop') in page.inner_text('#estop'),
          (page.inner_text('#tabs'), page.inner_text('#estop')))

    print('== القيادة بالعصا ==')
    reset_world(e)
    stick_down(page, 0, 1.0)
    ok = wait_for(lambda: wheels(e)[0] > 50 and wheels(e)[1] > 50, 2.0)
    l, r = wheels(e)
    check('عصا للأمام ← العجلتان للأمام', ok, (l, r))
    check('العجلتان متساويتان تقريبًا (استقامة)', abs(l - r) <= 20, (l, r))
    check('الوضع صار يدويًا (m=1)', wait_for(lambda: js(page, N + '.T.m') == 1, 1.5), js(page, N + '.T.m'))
    check('السرعة محدودة بالترس المتوسط (≤ 0.72×255)', max(l, r) <= 0.72 * 255 + 8, (l, r))
    page.wait_for_timeout(300)
    page.mouse.up()
    stopped = wait_for(lambda: wheels(e) == (0, 0), 1.0)
    check('ترك العصا ← توقف خلال ثانية', stopped, wheels(e))

    reset_world(e)
    stick_down(page, 1.0, 0)
    ok = wait_for(lambda: wheels(e)[0] > 40 and wheels(e)[1] < -40, 2.0)
    check('عصا لليمين ← دوران في المكان (يسار أمام، يمين خلف)', ok, wheels(e))
    page.wait_for_timeout(700)
    check('اتجاه الروبوت يزداد (دوران يمين)', rig.pose[2] > 10, rig.pose)
    page.mouse.up(); wait_for(lambda: wheels(e) == (0, 0), 1.0)

    print('== الحارس يمنع الاصطدام بالجدار (حدّه يتغير مع السرعة) ==')
    reset_world(e)
    stick_down(page, 0, 1.0)
    slow_max = [0]
    def track():
        slow_max[0] = max(slow_max[0], js(page, N + '.G.slow') or 0)
        return rig.pose[1] > 60
    wait_for(track, 4)
    check('أثناء السير يكبر حدّ التباطؤ في التطبيق مع السرعة (> 20 سم)', slow_max[0] > 20, slow_max[0])
    page.wait_for_timeout(4500)
    y = rig.pose[1]
    check('لم يصطدم بالجدار (y < 140-8)', y < 132, round(y, 1))
    check('اقترب منه فعلًا (y > 90)', y > 90, round(y, 1))
    check('علم «الحارس يمنع» في القراءات', js(page, N + '.T.f') & 4, js(page, N + '.T.f'))
    check('التنبيه ظاهر في الواجهة', page.is_visible('#alert') and X('al.guard.t') in page.inner_text('#alert'), page.inner_text('#alert'))
    e.shot('10_guard_alert')
    page.mouse.up(); wait_for(lambda: wheels(e) == (0, 0), 1.5)

    print('== الإيقاف الطارئ (إصبع على العصا + إصبع ثانٍ على زر الإيقاف) ==')
    reset_world(e)
    cdp = page.context.new_cdp_session(page)
    def touch(kind, pts):
        cdp.send('Input.dispatchTouchEvent', {'type': kind, 'touchPoints': pts})
    sx, sy, sw = stick_box(page)
    eb = page.locator('#estop').bounding_box()
    ex, ey = eb['x'] + eb['width'] / 2, eb['y'] + eb['height'] / 2
    p1 = {'x': sx, 'y': sy, 'id': 1}
    touch('touchStart', [p1])
    p1 = {'x': sx, 'y': sy - sw * 0.33, 'id': 1}
    touch('touchMove', [p1])
    check('الإصبع الأول على العصا ← يتقدّم', wait_for(lambda: wheels(e)[0] > 50, 2.5), wheels(e))
    p2 = {'x': ex, 'y': ey, 'id': 2}
    touch('touchStart', [p1, p2])
    check('لمس زر الإيقاف ← المحركات 0 خلال 0.5 ثانية', wait_for(lambda: wheels(e) == (0, 0), 0.5), wheels(e))
    check('وضع الروبوت خمول بعد الإيقاف', wait_for(lambda: js(page, N + '.T.m') == 0, 1.5), js(page, N + '.T.m'))
    check('العصا أُعيدت للمركز في الواجهة', js(page, N + '.Drive.active') is False)
    p1 = {'x': sx + 25, 'y': sy - sw * 0.33, 'id': 1}
    touch('touchMove', [p1, p2])                          # الإصبع الأول ما زال على العصا ويتحرك
    page.wait_for_timeout(500)
    check('تحريك الإصبع الأول بعد الإيقاف لا يُحرّك الروبوت', wheels(e) == (0, 0) and js(page, N + '.Drive.active') is False, wheels(e))
    touch('touchEnd', [p1]); page.wait_for_timeout(250); touch('touchEnd', [])
    page.wait_for_timeout(400)
    check('لا حركة بعد رفع الإصبعين', wheels(e) == (0, 0), wheels(e))
    # وبعد الإيقاف تعمل العصا من جديد عند لمسة جديدة
    touch('touchStart', [{'x': sx, 'y': sy, 'id': 3}])
    touch('touchMove', [{'x': sx, 'y': sy - sw * 0.33, 'id': 3}])
    check('لمسة جديدة على العصا بعد الإيقاف تعمل', wait_for(lambda: wheels(e)[0] > 50, 2.5), wheels(e))
    touch('touchEnd', [])
    check('رفع الإصبع ← توقف', wait_for(lambda: wheels(e) == (0, 0), 1.2), wheels(e))

    print('== أمان انقطاع الصفحة (deadman + حارس الجسر) ==')
    reset_world(e)
    stops0 = rig.state()['stops']
    stick_down(page, 0, 1.0)
    wait_for(lambda: wheels(e)[0] > 50, 2)
    js(page, N + '.Link.pause()')                       # الصفحة «تجمّدت» والإصبع ما زال على العصا
    check('الأردوينو يوقف المحركات وحده خلال ~0.8 ثانية', wait_for(lambda: wheels(e) == (0, 0), 1.0), wheels(e))
    page.wait_for_timeout(1500)
    check('حارس الجسر أرسل {"N":100} بعد ثانيتين', rig.state()['stops'] > stops0, rig.state()['stops'])
    js(page, N + '.Link.resume()')
    page.mouse.up()
    wait_for(lambda: wheels(e) == (0, 0), 1.5)
    page.wait_for_timeout(600)
    check('الاتصال عاد بعد الاستئناف', page.get_attribute('#app', 'data-conn') == 'ok')

    print('== لوحة الرأس ==')
    box = page.locator('#head').bounding_box()
    page.mouse.move(box['x'] + box['width'] / 2, box['y'] + box['height'] / 2); page.mouse.down()
    page.mouse.move(box['x'] + box['width'] - 4, box['y'] + box['height'] / 2, steps=8); page.mouse.up()
    check('السحب لأقصى اليمين ← السيرفو ≈ 10°', wait_for(lambda: rig.head < 20, 2.5), round(rig.head, 1))
    page.mouse.move(box['x'] + 4, box['y'] + box['height'] / 2); page.mouse.down()
    page.mouse.move(box['x'] + 3, box['y'] + box['height'] / 2, steps=3); page.mouse.up()
    check('السحب لأقصى اليسار ← السيرفو ≈ 170°', wait_for(lambda: rig.head > 160, 2.5), round(rig.head, 1))
    cxh, cyh = box['x'] + box['width'] / 2, box['y'] + box['height'] / 2
    page.mouse.dblclick(cxh, cyh)
    check('نقرتان ← توسيط الرأس 90°', wait_for(lambda: abs(rig.head - 90) < 4, 2.5), round(rig.head, 1))
    check('زاوية الرأس تظهر في القراءات (p≈90)', wait_for(lambda: abs(js(page, N + '.T.p') - 90) <= 3, 1.5), js(page, N + '.T.p'))

    print('== المسح الراداري ==')
    reset_world(e, 'room')
    page.click('#tabs button[data-tab=radar]')
    page.wait_for_timeout(500)
    e.shot('20_radar_before')
    page.click('#rGo')
    check('زر المسح صار «إلغاء المسح»', wait_for(lambda: page.inner_text('#rGo') == X('radar.cancel'), 1.0), page.inner_text('#rGo'))
    done = wait_for(lambda: js(page, N + '.Radar.busy') is False, 25.0, 0.1)
    pts = js(page, N + '.Radar.pts')
    check('انتهى المسح', done)
    check('وصلت 17 نقطة (10..170 بخطوة 10)', len(pts) == 17, len(pts))
    by = {p['a']: p['c'] for p in pts}
    check('نقطة الأمام (90°) ≈ 140 سم', 90 in by and abs(by[90] - 140) <= 8, by.get(90))
    near = min((p['c'], p['a']) for p in pts if p['c'] > 0)
    check('أقرب جسم هو الصندوق (≈ 60 سم عند 40–70°)', 40 <= near[0] <= 80 and 40 <= near[1] <= 70, near)
    check('الجدار اليساري ≈ 120–140 سم عند 150°', 150 in by and 100 <= by[150] <= 150, by.get(150))
    check('الرأس عاد للوسط بعد المسح', wait_for(lambda: abs(rig.head - 90) < 6, 3.0), round(rig.head, 1))
    page.wait_for_timeout(500)
    check('خانة «أقرب جسم» تُعرض', X('cm') in page.inner_text('#rNear'), page.inner_text('#rNear'))
    check('خانة «أوسع اتجاه» تُعرض', X('cm') in page.inner_text('#rWide'), page.inner_text('#rWide'))
    e.shot('21_radar_after')
    wide = js(page, N + '.Radar.stats()')['wide']
    print('      أوسع اتجاه:', wide)
    check('زر «اتجه إلى الأوسع» مفعّل', page.is_enabled('#rTurn'))
    # نقر على الرادار لتوجيه الرأس
    cv = page.locator('#cvFull').bounding_box()
    page.mouse.click(cv['x'] + cv['width'] * 0.78, cv['y'] + cv['height'] * 0.45)
    check('النقر على الرادار يوجّه الرأس إلى اليمين (<70°)', wait_for(lambda: rig.head < 70, 2.5), round(rig.head, 1))
    page.click('#shRadar .x'); page.wait_for_timeout(400)
    page.mouse.dblclick(cxh, cyh)
    wait_for(lambda: abs(rig.head - 90) < 5, 2.5)

    print('== الاستدارة بالجيرو ==')
    reset_world(e)
    h0 = rig.pose[2]
    page.click('#qR')
    check('الأزرار تُعطَّل أثناء الاستدارة', wait_for(lambda: page.is_disabled('#qR'), 1.0))
    ok = wait_for(lambda: page.is_enabled('#qR'), 10.0, 0.1)
    page.wait_for_timeout(300)
    dh = rig.pose[2] - h0
    check('استدار يمينًا ≈ 90° (±15)', ok and 75 <= dh <= 105, round(dh, 1))
    h0 = rig.pose[2]
    page.click('#qL'); wait_for(lambda: page.is_enabled('#qL'), 10.0, 0.1); page.wait_for_timeout(300)
    dh = rig.pose[2] - h0
    check('استدار يسارًا ≈ 90° (±15)', -105 <= dh <= -75, round(dh, 1))

    print('== الأوضاع ==')
    page.click('#tabs button[data-tab=modes]')
    page.wait_for_timeout(500)
    e.shot('30_modes')
    reset_world(e)
    page.click('#modeList .mrow[data-m="3"]')
    check('تجنّب العوائق ← m=3', wait_for(lambda: js(page, N + '.T.m') == 3, 2.0), js(page, N + '.T.m'))
    check('الزر المختار مُظلَّل', page.get_attribute('#modeList .mrow[data-m="3"]', 'aria-pressed') == 'true')
    check('الروبوت يتحرك في الوضع التلقائي', wait_for(lambda: wheels(e)[0] != 0 or wheels(e)[1] != 0, 2.5), wheels(e))
    page.click('#modeList .mrow[data-m="4"]')
    check('متابعة ← m=4', wait_for(lambda: js(page, N + '.T.m') == 4, 2.0), js(page, N + '.T.m'))
    page.click('#modeList .mrow[data-m="5"]')
    check('رقص ← m=5', wait_for(lambda: js(page, N + '.T.m') == 5, 2.0), js(page, N + '.T.m'))
    check('خيارات الرقصة تظهر', page.is_visible('#danceCard'))
    page.click('#danceChips button[data-n="2"]')
    page.wait_for_timeout(300)
    e.shot('31_modes_dance')
    check('اللوح مفتوح وزر الإيقاف ظاهر فوقه', page.evaluate("document.getElementById('app').dataset.sheet") == 'modes' and page.is_visible('#estop'))
    page.click('#estop')                                    # إيقاف طارئ بالماوس أثناء الرقص واللوح مفتوح (Playwright يرفض النقر إن غطّاه الحاجب)
    check('إيقاف طارئ أثناء وضع تلقائي ← خمول والمحركات 0', wait_for(lambda: js(page, N + '.T.m') == 0 and wheels(e) == (0, 0), 1.5), (js(page, N + '.T.m'), wheels(e)))
    page.click('#modeList .mrow[data-m="3"]')
    wait_for(lambda: js(page, N + '.T.m') == 3, 2.0)
    page.click('#modeList .mrow[data-m="0"]')
    check('خمول ← m=0 والمحركات 0', wait_for(lambda: js(page, N + '.T.m') == 0 and wheels(e) == (0, 0), 2.0), (js(page, N + '.T.m'), wheels(e)))
    # لون الإضاءة
    page.click('#swatches button:nth-child(2)')
    page.wait_for_timeout(400)
    page.click('#shModes .x'); page.wait_for_timeout(350)

    print('== الضبط ==')
    page.click('#tabs button[data-tab=set]')
    wait_for(lambda: page.is_enabled('input[aria-label="%s"]' % X('p.3')), 6.0)
    check('كل معاملات الضبط قُرئت من الجهاز', wait_for(lambda: page.evaluate("[...document.querySelectorAll('#setBody input[type=range]')].every(i => i.dataset.read)"), 10.0),
          page.evaluate("[...document.querySelectorAll('#setBody input[type=range]')].filter(i => !i.dataset.read).map(i => i.getAttribute('aria-label'))"))
    page.wait_for_timeout(300)
    check('شريط أقصى سرعة يعرض 255', page.eval_on_selector('input[aria-label="%s"]' % X('p.1'), 'e=>+e.value') == 255)
    check('مسافة التوقف تعرض 15', page.eval_on_selector('input[aria-label="%s"]' % X('p.3'), 'e=>+e.value') == 15)
    check('مسافة التباطؤ تعرض 40', page.eval_on_selector('input[aria-label="%s"]' % X('p.4'), 'e=>+e.value') == 40)
    slider = lambda k: page.eval_on_selector('input[aria-label="%s"]' % X(k), 'e=>[+e.value, e.disabled, e.closest(".set").classList.contains("dim")]')
    sw_on = lambda k: page.get_attribute('button.sw[aria-label="%s"]' % X(k), 'aria-checked') == 'true'
    check('«مسافة حسب السرعة» مفعّلة (المعامل 15)', sw_on('p.15'))
    check('مسافة التباطؤ الثابتة باهتة ومعطّلة في الوضع الديناميكي', slider('p.4')[1:] == [True, True], slider('p.4'))
    check('سرعة السيارة القصوى 60 ومسافة الكبح 12 (فعّالتان)', slider('p.16') == [60, False, False] and slider('p.17') == [12, False, False], (slider('p.16'), slider('p.17')))
    check('أزمنة الإقلاع/التوقف/الدوران 350/200/200 (فعّالة)', [slider(k)[0] for k in ('p.18', 'p.19', 'p.20')] == [350, 200, 200] and not any(slider(k)[1] for k in ('p.18', 'p.19', 'p.20')),
          [slider(k) for k in ('p.18', 'p.19', 'p.20')])
    check('لا يوجد إعداد لسرعة الريموت (أُزيل الريموت)', page.evaluate("[...document.querySelectorAll('#setBody b')].every(b => !/IR|ريموت/.test(b.textContent))"))
    page.click('button.sw[aria-label="%s"]' % X('p.15'))
    check('إيقاف «مسافة حسب السرعة» يصل للجهاز ويفعّل مسافة التباطؤ ويبهت سرعة/كبح', wait_for(lambda: js(page, N + '.Settings') is not None and slider('p.4')[1:] == [False, False] and slider('p.16')[1:] == [True, True], 3.0), (slider('p.4'), slider('p.16')))
    check('الوضع الثابت: حدّا الحارس من الجهاز 15/40', wait_for(lambda: js(page, N + '.G.stop') == 15 and js(page, N + '.G.slow') == 40, 3.0), js(page, 'JSON.stringify(' + N + '.G)'))
    page.click('button.sw[aria-label="%s"]' % X('p.15'))
    check('إعادة تفعيله ← 15/20 من جديد', wait_for(lambda: js(page, N + '.G.slow') == 20 and slider('p.4')[1:] == [True, True], 3.0), js(page, 'JSON.stringify(' + N + '.G)'))
    page.click('button.sw[aria-label="%s"]' % X('p.6'))
    check('إيقاف التسارع الناعم يبهت الأزمنة الثلاثة', wait_for(lambda: all(slider(k)[1:] == [True, True] for k in ('p.18', 'p.19', 'p.20')), 3.0), [slider(k) for k in ('p.18', 'p.19', 'p.20')])
    page.click('button.sw[aria-label="%s"]' % X('p.6'))
    wait_for(lambda: not slider('p.18')[1], 3.0)
    page.eval_on_selector('input[aria-label="%s"]' % X('p.3'), "e=>{e.value=30;e.dispatchEvent(new Event('input'));e.dispatchEvent(new Event('change'));}")
    check('تغيير مسافة التوقف يصل إلى الجهاز (G.stop=30)', wait_for(lambda: js(page, N + '.G.stop') == 30, 3.0), js(page, N + '.G.stop'))
    page.eval_on_selector('input[aria-label="%s"]' % X('p.3'), "e=>{e.value=15;e.dispatchEvent(new Event('input'));e.dispatchEvent(new Event('change'));}")
    wait_for(lambda: js(page, N + '.G.stop') == 15, 3.0)
    e.shot('40_settings')
    page.evaluate("document.querySelector('#setBody').scrollTop = 900")
    page.wait_for_timeout(200)
    e.shot('41_settings_scrolled')
    diag = page.inner_text('.diag')
    check('معلومات الاتصال تعرض البرنامج 2.2.0 (البروتوكول 4) والجسر 1.1.0', 'NASSAR_CAR 2.2.0 (proto 4' in diag and 'bridge 1.1.0' in diag, diag[:160])
    page.click('#shSet .x'); page.wait_for_timeout(350)

    print('== الإصدار 2.2: الإعدادات محفوظة في الروبوت ، استعادة الافتراضي ، وقياس السرعة القصوى ==')
    sel = lambda k: 'input[aria-label="%s"]' % X(k)
    val = lambda k: page.eval_on_selector(sel(k), 'e=>+e.value')
    def set_slider(k, v):
        page.eval_on_selector(sel(k), "(e,v)=>{e.value=v;e.dispatchEvent(new Event('input'));e.dispatchEvent(new Event('change'));}", v)
    page.click('#tabs button[data-tab=set]')
    wait_for(lambda: page.is_enabled(sel('p.9')), 6.0)
    cards = lambda: page.evaluate("[...document.querySelectorAll('#setBody .card[data-proto]')].map(c => !c.hidden && c.offsetParent !== null)")
    check('بطاقتا «قياس السرعة القصوى» و«استعادة الافتراضي» ظاهرتان مع البروتوكول 4', wait_for(lambda: cards() == [True, True], 3.0), cards())
    set_slider('p.9', 800)
    check('مهلة الإيقاف 800 وصلت للجهاز', wait_for(lambda: js(page, N + '.Settings.vals[9]') == 800, 3.0), js(page, N + '.Settings.vals[9]'))
    page.click('#shSet .x'); page.wait_for_timeout(350)
    time.sleep(2.6)                                                       # يُحفظ بعد ثانيتين من آخر تغيير
    rig.reboot_uno()                                                      # فصل البطارية وإعادتها: تبقى EEPROM
    n0 = js(page, N + '.T.n')
    check('بعد إطفاء الأردوينو وتشغيله تعود القراءات', wait_for(lambda: js(page, N + '.T.n') > n0 + 3, 12.0, 0.2), (n0, js(page, N + '.T.n')))
    js(page, N + ".Settings.vals[9] = 0; document.querySelector('" + sel('p.9') + "').value = 100")   # ننسى القيمة المعروفة
    page.click('#tabs button[data-tab=set]')
    check('مهلة الإيقاف ما زالت 800 بعد إعادة التشغيل (قُرئت من الجهاز)', wait_for(lambda: js(page, N + '.Settings.vals[9]') == 800 and val('p.9') == 800, 6.0),
          (js(page, N + '.Settings.vals[9]'), val('p.9')))
    rst = page.locator('#setBody .card[data-proto] button').nth(1)
    rst.scroll_into_view_if_needed(); page.wait_for_timeout(200)
    rst.click()
    check('اللمسة الأولى تطلب التأكيد فقط', rst.inner_text() == X('rst.go') and 'warn' in rst.get_attribute('class') and js(page, N + '.Settings.vals[9]') == 800,
          (rst.inner_text(), rst.get_attribute('class')))
    e.shot('42_reset_confirm')
    page.wait_for_timeout(4400)
    check('بلا لمسة ثانية يعود الزر كما كان بعد 4 ثوانٍ', rst.inner_text() == X('rst.b') and 'ghost' in rst.get_attribute('class'), rst.inner_text())
    rst.click(); page.wait_for_timeout(150); rst.click()
    check('لمستان ← «أُعيدت إعدادات السيارة إلى الافتراضي»', wait_for(lambda: page.inner_text('#toast') == X('toast.rst'), 3.0), page.inner_text('#toast'))
    check('القيم تُقرأ من جديد: مهلة الإيقاف 500', wait_for(lambda: js(page, N + '.Settings.vals[9]') == 500 and val('p.9') == 500, 6.0), (js(page, N + '.Settings.vals[9]'), val('p.9')))
    reset_world(e)                                                        # الروبوت في البداية يواجه جدارًا على 140 سم
    page.wait_for_timeout(400)
    cal = page.locator('#setBody .card[data-proto] button').nth(0)
    cal.scroll_into_view_if_needed(); page.wait_for_timeout(200)
    cal.click(); page.wait_for_timeout(150); cal.click()
    check('أثناء القياس: الزر معطّل ويقول «%s»' % X('cal.run'), wait_for(lambda: cal.is_disabled() and cal.inner_text() == X('cal.run'), 2.0), cal.inner_text())
    check('الروبوت يتقدّم بأقصى قدرة نحو الجدار', wait_for(lambda: min(wheels(e)) >= 250, 3.0), wheels(e))
    e.shot('43_measuring')
    pat = re.escape(X('toast.cal', '@@')).replace('@@', r'(\d+)')
    got = wait_for(lambda: re.fullmatch(pat, page.inner_text('#toast')), 8.0, 0.05)
    v = int(got.group(1)) if got else None
    check('رسالة السرعة المقيسة ≈ 56 سم/ث (سرعة الروبوت المحاكى بأقصى قدرة 0.22 × 255)', v is not None and 52 <= v <= 60, page.inner_text('#toast'))
    check('منزلقة «سرعة السيارة القصوى» صارت القيمة المقيسة', v is not None and wait_for(lambda: val('p.16') == v and js(page, N + '.Settings.vals[16]') == v, 2.0), (val('p.16'), v))
    check('توقف الروبوت قبل الجدار بأكثر من 25 سم', wait_for(lambda: wheels(e) == (0, 0), 2.0) and rig.pose[1] <= 140 - 25, (wheels(e), round(rig.pose[1], 1)))
    check('الزر عاد لحالته', wait_for(lambda: cal.is_enabled() and cal.inner_text() == X('cal.b'), 2.0), cal.inner_text())
    reset_world(e, 'close')                                               # جدار على 30 سم: لا مكان للقياس
    page.wait_for_timeout(400)
    cal.click(); page.wait_for_timeout(150); cal.click()
    check('جدار قريب جدًا ← رسالة الخطأ 7 ولا حركة', wait_for(lambda: page.inner_text('#toast') == X('err.7'), 4.0) and wheels(e) == (0, 0), (page.inner_text('#toast'), wheels(e)))
    reset_world(e, 'room')
    page.click('#shSet .x'); page.wait_for_timeout(350)

    print('== انقطاع Wi-Fi واسترجاعه ==')
    reset_world(e)
    stick_down(page, 0, 1.0)
    wait_for(lambda: wheels(e)[0] > 50, 2)
    e.web.drop_api = True
    check('تظهر حالة «انقطع»', wait_for(lambda: page.get_attribute('#app', 'data-conn') == 'lost', 6.0), page.get_attribute('#app', 'data-conn'))
    check('الروبوت توقف (الأردوينو/الجسر)', wait_for(lambda: wheels(e) == (0, 0), 2.0), wheels(e))
    check('تنبيه انقطاع الاتصال ظاهر', page.is_visible('#alert') and X('al.lost.t') in page.inner_text('#alert'), page.inner_text('#alert'))
    e.shot('50_lost')
    page.mouse.up()
    e.web.drop_api = False
    check('عاد الاتصال تلقائيًا', wait_for(lambda: page.get_attribute('#app', 'data-conn') == 'ok', 8.0))
    n0 = js(page, N + '.T.n'); page.wait_for_timeout(1500)
    check('القراءات تتجدد بعد العودة', js(page, N + '.T.n') > n0 + 2, (n0, js(page, N + '.T.n')))
    check('لا حركة بعد العودة', wheels(e) == (0, 0), wheels(e))

    print('== إعادة تشغيل الأردوينو (تتوقف القراءات ثم تعاد تلقائيًا) ==')
    rig.reset_uno()
    n0 = js(page, N + '.T.n')
    check('القراءات تعود بعد إعادة التشغيل (إعادة تفعيل تلقائية)', wait_for(lambda: js(page, N + '.T.n') > n0 + 3, 12.0, 0.2), (n0, js(page, N + '.T.n')))
    check('لا تنبيه خطأ بعد الاسترجاع', wait_for(lambda: not page.is_visible('#alert'), 4.0), page.inner_text('#alert'))

    print('== قطع رابط الأردوينو (مفتاح Upload مثلًا) ==')
    rig.cut_uno = True
    check('تنبيه «لا تصل بيانات من الأردوينو»', wait_for(lambda: page.is_visible('#alert') and X('al.nouno.t') in page.inner_text('#alert'), 8.0), page.inner_text('#alert'))
    e.shot('51_uno_silent')
    rig.cut_uno = False
    check('يزول التنبيه عند عودة الرابط', wait_for(lambda: not page.is_visible('#alert'), 10.0, 0.2), page.inner_text('#alert'))

    print('== بطارية ضعيفة ورفع الروبوت ==')
    rig.sim.adc(3, 700)
    check('تنبيه البطارية الضعيفة', wait_for(lambda: page.is_visible('#alert') and X('al.batt.t') in page.inner_text('#alert'), 5.0), page.inner_text('#alert'))
    check('شارة البطارية حمراء', page.get_attribute('#pBatt', 'data-lv') == 'low', page.get_attribute('#pBatt', 'data-lv'))
    rig.sim.adc(3, 900)
    for ch in (0, 1, 2):
        rig.sim.adc(ch, 4900)
    check('تنبيه «مرفوع عن الأرض»', wait_for(lambda: page.is_visible('#alert') and X('al.lift.t') in page.inner_text('#alert'), 5.0), page.inner_text('#alert'))
    for ch in (0, 1, 2):
        rig.sim.adc(ch, 0)
    check('يزول التنبيه عند وضعه على الأرض', wait_for(lambda: not page.is_visible('#alert'), 5.0, 0.2), page.inner_text('#alert'))

    print('== التفضيلات وحفظها ==')
    page.click('#gear button[data-g="2"]')
    page.click('#tabs button[data-tab=set]'); page.wait_for_timeout(500)
    page.click('button[aria-label="%s"]' % X('ph.lefty')); page.wait_for_timeout(200)
    check('تبديل اليد: الصفحة تتحول', page.get_attribute('#app', 'data-lefty') == '1')
    page.click('#shSet .x'); page.wait_for_timeout(350)
    page.reload()
    page.wait_for_selector('#app[data-conn=ok]', timeout=15000)
    check('اليد اليسرى محفوظة بعد إعادة التحميل', page.get_attribute('#app', 'data-lefty') == '1')
    check('الترس السريع محفوظ', js(page, N + '.Drive.gear') == 2, js(page, N + '.Drive.gear'))
    page.click('#gear button[data-g="1"]')
    page.click('#tabs button[data-tab=set]'); page.wait_for_timeout(500)
    page.click('button[aria-label="%s"]' % X('ph.lefty')); page.wait_for_timeout(200)
    page.click('#shSet .x'); page.wait_for_timeout(350)

    print('== لوحة المفاتيح ==')
    reset_world(e)
    page.keyboard.down('ArrowUp')
    check('السهم للأعلى ← تقدّم', wait_for(lambda: wheels(e)[0] > 50 and wheels(e)[1] > 50, 2.0), wheels(e))
    page.keyboard.up('ArrowUp')
    check('رفع المفتاح ← توقف', wait_for(lambda: wheels(e) == (0, 0), 1.2), wheels(e))
    page.keyboard.down('ArrowUp'); wait_for(lambda: wheels(e)[0] > 50, 2)
    page.keyboard.press('Space')
    check('المسافة = إيقاف طارئ', wait_for(lambda: wheels(e) == (0, 0), 0.6), wheels(e))
    page.keyboard.up('ArrowUp')

    print('== الفيديو ==')
    check('الفيديو يعمل (img.naturalWidth>0)', wait_for(lambda: page.evaluate("document.getElementById('cam').naturalWidth") > 0, 6.0), page.evaluate("document.getElementById('cam').naturalWidth"))
    check('لافتة الفيديو مخفية', not page.is_visible('#veil'))
    e.shot('60_video')
    page.click('#btnVideo')
    check('إيقاف الفيديو ← لافتة «الفيديو متوقف»', wait_for(lambda: page.is_visible('#veil') and page.inner_text('#veilT') == X('veil.off.t'), 2.0), page.inner_text('#veilT'))
    check('الخادم لا يبثّ بعد الإيقاف', wait_for(lambda: e.web.stream_clients == 0, 4.0), e.web.stream_clients)
    page.click('#veilBtn')
    check('تشغيل الفيديو من اللافتة', wait_for(lambda: page.evaluate("document.getElementById('cam').naturalWidth") > 0 and not page.is_visible('#veil'), 6.0))
    page.click('#tabs button[data-tab=set]'); page.wait_for_timeout(400)
    page.click('#shSet .chips button:has-text("%s")' % X('v.q.3')); page.wait_for_timeout(500)
    check('جودة الصورة تصل للكاميرا (q=3)', e.web.cam_q == 3, e.web.cam_q)
    page.click('#shSet .chips button:has-text("%s")' % X('v.q.1')); page.wait_for_timeout(400)
    check('جودة عادية (q=1)', e.web.cam_q == 1, e.web.cam_q)
    page.click('#shSet .x'); page.wait_for_timeout(350)

    print('== سلامة الرابط بعد كل هذا ==')
    st = js(page, '({gaps:%s.Link.gaps, txfull:%s.Link.txfull, bad:%s.Link.bad, resets:%s.Link.resets, n:%s.Link.n})' % ((N,) * 5))
    print('      ', st, rig.state())
    check('لا أعلام «سيئة» (bad) ولا امتلاء طابور (txfull)', st['bad'] == 0 and st['txfull'] == 0, st)
    check('لا إعادة تشغيل للجسر', st['resets'] == 0, st)
    check('الجسر لم يُسقط أوامر', rig.state()['txdrop'] == 0, rig.state()['txdrop'])
    check('لا أخطاء JavaScript', not e.errors, e.errors[:3])
    errs = [c for c in e.console if c[0] == 'error' and 'ERR_' not in c[1]]
    check('لا أخطاء في الـconsole', not errs, errs[:3])

    print('== لقطات التصميم ==')
    reset_world(e)
    page.wait_for_timeout(500)
    e.shot('70_portrait_final')
    page.set_viewport_size({'width': 844, 'height': 390})
    page.wait_for_timeout(700)
    e.shot('71_landscape_final')
    page.click('#tabs button[data-tab=radar]'); page.wait_for_timeout(600)
    e.shot('72_landscape_radar')
    page.click('#shRadar .x'); page.wait_for_timeout(400)
    page.click('#tabs button[data-tab=modes]'); page.wait_for_timeout(600)
    e.shot('73_landscape_modes')
sys.exit(summary())
