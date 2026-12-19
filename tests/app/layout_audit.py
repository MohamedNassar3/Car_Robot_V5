"""
فحص تخطيط الواجهة على مقاسات هواتف مختلفة (عمودي وأفقي) وفي أسوأ حالات النص:
لا عنصر خارج الشاشة ، لا تراكب بين عناصر التحكم ، لا تمرير أفقي ، وأهداف اللمس ليست صغيرة.
يلتقط صورًا إلى SHOTS/layout_<WxH>.png للمراجعة بالعين.
"""
from e2e_lib import *

SIZES = [(320, 568), (360, 640), (360, 740), (375, 667), (390, 844), (412, 915), (430, 932),
         (568, 320), (640, 360), (740, 360), (844, 390), (915, 412), (932, 430)]

IDS = ['#estop', '#btnVideo', '#btnFs', '#pConn', '#pBatt', '#pMode', '#stick', '#gear', '.quick', '#head', '#tabs',
       '#scopeMini', '#alert']

JS = """(ids) => {
  const out = {};
  for (const id of ids) {
    const e = document.querySelector(id);
    if (!e) { out[id] = null; continue; }
    const cs = getComputedStyle(e);
    if (cs.display === 'none' || cs.visibility === 'hidden' || e.hidden) { out[id] = null; continue; }
    const b = e.getBoundingClientRect();
    out[id] = [b.left, b.top, b.right, b.bottom];
  }
  // أبناء يخرجون من حاوياتهم ، ومحتوى أعرض من عنصره (نص مقصوص)
  const spill = [];
  const vis = e => { const cs = getComputedStyle(e); if (cs.display === 'none' || cs.visibility === 'hidden') return false; for (let p = e; p && p !== document.body; p = p.parentElement) { if (p.hidden) return false; } return true; };
  for (const e of document.querySelectorAll('.quick button, #gear button, #tabs button, .hud > *, .vtools > *')) {
    if (!vis(e) || e.closest('.sheet')) continue;
    const p = e.parentElement.getBoundingClientRect(), b = e.getBoundingClientRect();
    if (b.left < p.left - 0.5 || b.right > p.right + 0.5) spill.push((e.id || e.className || e.tagName) + ' يخرج من حاويته (' + Math.round(b.left) + '..' + Math.round(b.right) + ' ضمن ' + Math.round(p.left) + '..' + Math.round(p.right) + ')');
  }
  for (const e of document.querySelectorAll('button, .pill, .alert, .seg, .quick')) {
    if (!vis(e) || e.closest('.sheet')) continue;
    if (e.scrollWidth > e.clientWidth + 1) spill.push((e.id || e.className || e.tagName) + ' محتواه أعرض منه (' + e.scrollWidth + ' > ' + e.clientWidth + ')');
  }
  return {vw: innerWidth, vh: innerHeight, sw: document.documentElement.scrollWidth, sh: document.documentElement.scrollHeight, boxes: out, spill: spill};
}"""

# العناصر التي يجب ألا تتراكب مع بعضها
PAIRS = [('#estop', '#btnVideo'), ('#estop', '#btnFs'), ('#btnVideo', '#btnFs'), ('#estop', '#pConn'), ('#estop', '#pBatt'),
         ('#estop', '#pMode'), ('#pConn', '#pBatt'), ('#pBatt', '#pMode'), ('#pConn', '#pMode'), ('#btnFs', '#pMode'),
         ('#btnVideo', '#pMode'), ('#btnFs', '#pBatt'),
         ('#stick', '#gear'), ('#stick', '.quick'), ('#stick', '#head'), ('#gear', '.quick'), ('.quick', '#head'), ('#gear', '#head'),
         ('#tabs', '#stick'), ('#tabs', '#head'), ('#tabs', '.quick'), ('#tabs', '#gear'),
         ('#tabs', '#estop'), ('#tabs', '#pMode'), ('#tabs', '#pConn'), ('#tabs', '#pBatt'), ('#tabs', '#btnVideo'), ('#tabs', '#btnFs'),
         ('#scopeMini', '#stick'), ('#scopeMini', '#head'), ('#scopeMini', '.quick'), ('#scopeMini', '#gear'),
         ('#scopeMini', '#tabs'), ('#scopeMini', '#estop')]


SHEET_JS = """(sel) => {
  const sh = document.querySelector(sel), body = sh.querySelector('.body'), r = sh.getBoundingClientRect(), bad = [];
  if (body.scrollWidth > body.clientWidth + 1) bad.push('تمرير أفقي داخل اللوح: ' + body.scrollWidth + ' > ' + body.clientWidth);
  const vis = e => { const cs = getComputedStyle(e); return cs.display !== 'none' && cs.visibility !== 'hidden' && !e.closest('[hidden]'); };
  for (const e of sh.querySelectorAll('button, b, small, p, h2, .sec, .diag, .num, em, label')) {
    if (!vis(e)) continue;
    const b = e.getBoundingClientRect();
    if (b.width === 0 && b.height === 0) continue;
    if (b.left < r.left - 0.5 || b.right > r.right + 0.5) bad.push((e.id || e.className || e.tagName) + ' [' + (e.textContent || '').trim().slice(0, 24) + '] يخرج من اللوح: ' + Math.round(b.left) + '..' + Math.round(b.right) + ' ضمن ' + Math.round(r.left) + '..' + Math.round(r.right));
    if (e.tagName === 'BUTTON' && e.scrollWidth > e.clientWidth + 1) bad.push('زر مقصوص [' + (e.textContent || '').trim().slice(0, 24) + '] ' + e.scrollWidth + ' > ' + e.clientWidth);
  }
  return {bad: bad, top: r.top, h: r.height};
}"""


def sheet_audit(page, size, tag, e):
    issues = []
    for name, sel in (('radar', '#shRadar'), ('modes', '#shModes'), ('set', '#shSet')):
        page.click('#tabs button[data-tab=%s]' % name)
        page.wait_for_timeout(500)
        r = page.evaluate(SHEET_JS, sel)
        issues += ['%s: %s' % (name, m) for m in r['bad']]
        if name == 'set':
            tot = page.evaluate("document.querySelector('#setBody').scrollHeight")
            for i, y in enumerate((0, 0.34, 0.68, 1.0)):
                page.evaluate("(y) => { const b = document.querySelector('#setBody'); b.scrollTop = (b.scrollHeight - b.clientHeight) * y; }", y)
                page.wait_for_timeout(120)
                if tag in SHEET_SHOT_SIZES:
                    e.shot('sheet_%s_set%d' % (tag, i))
        elif tag in SHEET_SHOT_SIZES:
            e.shot('sheet_%s_%s' % (tag, name))
        page.click('%s .x' % sel)
        page.wait_for_timeout(350)
    return issues


SHEET_SHOT_SIZES = {'320x568', '390x844', '568x320', '844x390'}


def overlap(a, b, tol=1.0):
    return not (a[2] <= b[0] + tol or b[2] <= a[0] + tol or a[3] <= b[1] + tol or b[3] <= a[1] + tol)


def audit(page, size):
    d = page.evaluate(JS, IDS)
    vw, vh, bx = d['vw'], d['vh'], d['boxes']
    issues = []
    if d['sw'] > vw + 1:
        issues.append('تمرير أفقي: scrollWidth=%d > %d' % (d['sw'], vw))
    if d['sh'] > vh + 1:
        issues.append('تمرير رأسي: scrollHeight=%d > %d' % (d['sh'], vh))
    for k, b in bx.items():
        if b is None:
            continue
        if b[0] < -0.5 or b[2] > vw + 0.5 or b[1] < -0.5 or b[3] > vh + 0.5:
            issues.append('%s خارج الشاشة: %s (الشاشة %dx%d)' % (k, [round(v) for v in b], vw, vh))
    for a, b in PAIRS:
        if bx.get(a) and bx.get(b) and overlap(bx[a], bx[b]):
            issues.append('تراكب %s مع %s: %s %s' % (a, b, [round(v) for v in bx[a]], [round(v) for v in bx[b]]))
    issues += d['spill']
    for k in ('#estop', '#btnVideo', '#btnFs', '#pMode', '#stick', '#head'):
        b = bx.get(k)
        if b and (b[2] - b[0] < 30 or b[3] - b[1] < 30):
            issues.append('هدف لمس صغير %s: %dx%d' % (k, b[2] - b[0], b[3] - b[1]))
    return issues, d


if __name__ == '__main__':
    bad = 0
    only = set(sys.argv[1:])                      # مثال: python3 layout_audit.py 320x568 640x360
    with Env() as e:
        page = e.open()
        page.wait_for_timeout(1500)
        # أعرض اسم وضع قصير في لغة الجلسة (يُقاس فعليًا في الصفحة)
        names = [X('mode.%d.s' % m) for m in range(6)]
        widths = page.evaluate("""(ns) => { const n = document.getElementById('tMode'), out = []; for (const t of ns) { n._t = t; n.textContent = t; out.push(document.getElementById('pMode').getBoundingClientRect().width); } return out; }""", names)
        WIDE_MODE = names[widths.index(max(widths))]
        print('أعرض اسم وضع في %s: %r (%s)' % (LANG, WIDE_MODE, ['%.0f' % w for w in widths]))
        for (w, h) in SIZES:
            if only and ('%dx%d' % (w, h)) not in only:
                continue
            page.set_viewport_size({'width': w, 'height': h})
            page.wait_for_timeout(500)
            # ثلاث حالات: اتصال سليم بأعرض اسم وضع ، وانقطاع بنصه الأطول ، وتنبيه «لا برنامج» (أطول نص تنبيه)
            for st in ('ok', 'lost', 'alert'):
                if st == 'ok':
                    page.evaluate("""(m) => {
                        const s = (id, t) => { const n = document.getElementById(id); n._t = t; n.textContent = t; };
                        s('tMode', m); s('tBatt', '7.5 V');
                    }""", WIDE_MODE)
                elif st == 'lost':
                    page.evaluate("""([m, c]) => {
                        const s = (id, t) => { const n = document.getElementById(id); n._t = t; n.textContent = t; };
                        s('tConn', c); s('tMode', m); s('tBatt', '7.5 V');
                        document.getElementById('app').dataset.conn = 'lost';
                        window.__nassar.UI.alerts();
                    }""", [WIDE_MODE, X('conn.lost')])
                else:
                    page.evaluate("""([m]) => {
                        const s = (id, t) => { const n = document.getElementById(id); n._t = t; n.textContent = t; };
                        s('tMode', m); s('tBatt', '7.5 V');
                        document.getElementById('app').dataset.conn = 'ok';
                        window.__nassar.INFO.noFw = true; window.__nassar.UI.alerts();
                    }""", [WIDE_MODE])
                page.wait_for_timeout(150)
                issues, d = audit(page, (w, h))
                tag = '%dx%d %s' % (w, h, st)
                if issues:
                    bad += len(issues)
                    print('FAIL', tag)
                    for i in issues:
                        print('      -', i)
                else:
                    print('ok  ', tag)
                e.shot('layout_%dx%d_%s' % (w, h, st))
            page.reload()
            page.wait_for_selector('#app[data-conn=ok]', timeout=15000)
            page.wait_for_timeout(900)
            si = sheet_audit(page, (w, h), '%dx%d' % (w, h), e)
            if si:
                bad += len(si)
                print('FAIL', '%dx%d ألواح' % (w, h))
                for i in si:
                    print('      -', i)
            else:
                print('ok  ', '%dx%d ألواح' % (w, h))
            page.reload()
            page.wait_for_selector('#app[data-conn=ok]', timeout=15000)
            page.wait_for_timeout(600)
        print('JS errors:', e.errors)
    print('\nissues:', bad)
    sys.exit(1 if bad else 0)
