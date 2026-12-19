import os, sys, time, contextlib, json, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig as R

# ── لغة الواجهة المختبَرة: UI_LANG=en (الافتراضية) أو ar. النصوص تُقرأ من القاموس الحقيقي نفسه الذي في التطبيق ──
DICT_JS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'esp32cam', 'app', 'src', 'js', '01-i18n-dict.js')
def _load_dict():
    src = open(DICT_JS, encoding='utf-8').read()
    out = subprocess.run(['node', '-e', src + '\nprocess.stdout.write(JSON.stringify({I18N, LANGS}));'], capture_output=True, text=True, check=True).stdout
    return json.loads(out)
DICT = _load_dict()
LANG = os.environ.get('UI_LANG', 'en')
assert LANG in DICT['I18N'], LANG
def X(key, *args, lang=None):
    """نص القاموس للغة الجارية (أو lang) مع تعويض {0} {1}"""
    s = DICT['I18N'][lang or LANG][key]
    for i, a in enumerate(args):
        s = s.replace('{%d}' % i, str(a))
    return s


SHOTS = os.path.join(os.environ.get('SHOTS', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'shots')), LANG)   # لقطات الشاشة
os.makedirs(SHOTS, exist_ok=True)

PASS = FAIL = 0
def check(name, cond, info=''):
    global PASS, FAIL
    if cond:
        PASS += 1; print('  ok   ', name, ('— ' + str(info)) if info != '' else '')
    else:
        FAIL += 1; print('  FAIL ', name, ('— ' + str(info)) if info != '' else '')
def summary():
    print('\nRESULT: %d passed, %d failed' % (PASS, FAIL))
    return FAIL


class Env:
    """يشغّل: الروبوت الافتراضي + خادم الويب + متصفح Chromium (محاكاة هاتف)"""
    def __init__(self, scene='room', port=8080, viewport=(390, 844), mobile=True, sanitize=None, latency=(3, 12), launch=True, locale='ar-SA'):
        self.scene, self.port, self.viewport, self.mobile, self.sanitize, self.latency, self.launch = scene, port, viewport, mobile, sanitize, latency, launch
        self.locale = locale                                  # لغة المتصفح نفسه: نتركها عربية عمدًا لنثبت أن التطبيق إنجليزي افتراضيًا مهما كان الهاتف
        self.console = []
        self.errors = []

    def __enter__(self):
        self.rig = R.Rig(scene=self.scene, sanitize=self.sanitize)
        self.rig.start()
        self.web = R.Web(self.rig, self.port, self.port + 1, latency=self.latency)
        self.web.start()
        if self.launch:
            from playwright.sync_api import sync_playwright
            self.pw = sync_playwright().start()
            self.browser = self.pw.chromium.launch()
            self.ctx = self.browser.new_context(viewport={'width': self.viewport[0], 'height': self.viewport[1]}, device_scale_factor=2,
                                                has_touch=self.mobile, is_mobile=self.mobile, locale=self.locale)
            self.page = self.ctx.new_page()
            self.page.on('console', lambda m: self.console.append((m.type, m.text)))
            self.page.on('pageerror', lambda e: self.errors.append(str(e)))
        return self

    def url(self, lang='auto'):
        """lang='auto': لغة الجلسة المختبَرة (الإنجليزية = بلا وسيط ، أي الافتراضي) ؛ None: بلا وسيط دائمًا ؛ أو رمز لغة صريح"""
        # key: الصفحة تقود فقط بمفتاح التطبيق (وإلا صارت «للمشاهدة فقط») ؛ الخادم هنا يمثّل التطبيق فيكفيه أي مفتاح بالشكل الصحيح
        u = 'http://127.0.0.1:%d/?stream=http://127.0.0.1:%d/stream&key=%s' % (self.port, self.port + 1, '0' * 32)
        if lang == 'auto':
            lang = None if LANG == 'en' else LANG
        return u + ('&lang=' + lang if lang else '')

    def open(self, wait_ok=True, timeout=15000, lang='auto'):
        self.page.goto(self.url(lang))
        if wait_ok:
            self.page.wait_for_selector('#app[data-conn=ok]', timeout=timeout)
        return self.page

    def shot(self, name, full=False):
        p = os.path.join(SHOTS, name + '.png')
        self.page.screenshot(path=p, full_page=full)
        return p

    def __exit__(self, *a):
        try:
            if self.launch:
                self.browser.close(); self.pw.stop()
        finally:
            self.web.stop(); self.rig.stop()
