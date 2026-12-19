"""
اختبار تزامن للجسر: bridge_core.h الحقيقي مبنيًا بـ ThreadSanitizer ، وعدة خيوط «HTTP» تقصف الواجهة بأوامر عشوائية
بينما خيط الحلقة يضخّ الزمن والـUART من الأردوينو الحقيقي (المحاكي). أي سباق بيانات يُطبع كتحذير ويُفشل الاختبار.

التشغيل:
   LD_PRELOAD=$(gcc -print-file-name=libtsan.so) TSAN_OPTIONS="halt_on_error=0 exitcode=66" python3 stress_tsan.py [ثوانٍ]
"""
import os, sys, time, threading, random
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig as R

SECS = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
THREADS = 6

rg = R.Rig(scene='room', sanitize='thread')
rg.start()
stop = threading.Event()
stats = {'calls': 0, 'bytes': 0, 'errors': 0, 'frames': 0}
slock = threading.Lock()


def hammer(i):
    rnd = random.Random(1000 + i)
    since = 0
    n = e = by = fr = 0
    while not stop.is_set():
        k = rnd.random()
        if k < 0.40:
            body = b'{"N":10,"D1":%d,"D2":%d}' % (rnd.randint(-120, 120), rnd.randint(-120, 120))
        elif k < 0.50:
            body = b'{"N":100}'
        elif k < 0.65:
            body = b'{"H":"t%d","N":16,"D1":%d}' % (rnd.randint(0, 99), rnd.randint(1, 14))
        elif k < 0.72:
            body = b'{"H":"s%d","N":15,"D1":%d}' % (rnd.randint(0, 99), rnd.randint(10, 170))
        elif k < 0.76:
            body = b'garbage-not-a-frame'
        elif k < 0.80:
            body = b'{"N":19}{"N":19}{"N":19}'
        else:
            body = b''
        if rnd.random() < 0.03:
            since = 0                                            # صفحة جديدة تبدأ من الصفر
        out = rg.api(body, since)
        n += 1
        if out is None:
            e += 1
        else:
            by += len(out)
            head = out.split(b'\n', 1)[0]
            fr += out.count(b'\n')
            if head.startswith(b'{"q":'):
                try:
                    since = int(head[5:].split(b',', 1)[0])
                except ValueError:
                    pass
        time.sleep(rnd.random() * 0.006)
    with slock:
        stats['calls'] += n; stats['errors'] += e; stats['bytes'] += by; stats['frames'] += fr


ths = [threading.Thread(target=hammer, args=(i,)) for i in range(THREADS)]
for t in ths:
    t.start()
t0 = time.time()
flip = 0
while time.time() - t0 < SECS:
    time.sleep(0.5)
    flip ^= 1
    rg.lib.rig_stations(rg.h, 1 if flip else 2)                   # يتبدّل عدد المتصلين أثناء القصف
stop.set()
for t in ths:
    t.join(5)
st = rg.state()
rg.stop()
print('calls=%(calls)d errors=%(errors)d bytes=%(bytes)d frames=%(frames)d' % stats, '| rig:', st)
ok = stats['calls'] > 500 and stats['frames'] > 100
print('TSAN-STRESS', 'DONE' if ok else 'TOO-FEW-CALLS')
sys.exit(0 if ok else 1)
