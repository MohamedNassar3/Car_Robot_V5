#!/usr/bin/env python3
"""
rig.py — «روبوت افتراضي» لاختبار صفحة التحكم من الطرف إلى الطرف:

    متصفح حقيقي (Playwright)  ⇄  HTTP (خادم بايثون يحاكي httpd في ESP32)
        ⇄  bridge_core.h الحقيقي (مكتبة مشتركة C++ ، بقفل std::mutex حقيقي وخيوط حقيقية)
        ⇄  UART 9600 باود (FIFO بسعة 127 بايت كما في ESP32)
        ⇄  برنامج الأردوينو الحقيقي NASSAR_CAR_V2 (ملف ELF) داخل محاكي المعالج simavr

والعالم المحاكى: موقع الروبوت واتجاهه من سرعات عجلاته ، وحساس سونار يقرأ زاوية السيرفو الحقيقية من نبضات D10
ويقيس مسافة بإطلاق شعاع على عوائق (جدار وصندوق...) فيعطي مسحًا راداريًا واقعيًا.
"""
import ctypes, math, os, re, subprocess, sys, threading, time, json, io, gzip, random, socket
import http.server, socketserver, urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
ESP = os.path.abspath(os.path.join(HERE, '..', '..', 'esp32cam', 'NASSAR_CAR_ESP32'))
sys.path.insert(0, os.path.join(HERE, '..', 'uno-sim'))
from simlib import Sim                     # noqa: E402
from bench import motors, ELF as DEFAULT_ELF   # noqa: E402


def build_lib(sanitize=None):
    """يبني libbridge_rig.so من bridge_core.h الحقيقي"""
    out = os.path.join(HERE, 'libbridge_rig%s.so' % ('_' + sanitize if sanitize else ''))
    src = os.path.join(HERE, 'bridge_rig.cpp')
    newest = max(os.path.getmtime(src), os.path.getmtime(os.path.join(ESP, 'bridge_core.h')))
    if os.path.exists(out) and os.path.getmtime(out) >= newest:
        return out
    cmd = ['g++', '-std=gnu++11', '-O1', '-g', '-fPIC', '-shared', '-Wall', '-Wextra', '-I', ESP, src, '-o', out, '-pthread']
    if sanitize:
        cmd.insert(1, '-fsanitize=' + sanitize)
    subprocess.check_call(cmd)
    return out


class BridgeLib:
    def __init__(self, path):
        L = ctypes.CDLL(path)
        L.rig_new.restype = ctypes.c_void_p
        for n, a in (('rig_free', [ctypes.c_void_p]), ('rig_set_time', [ctypes.c_void_p, ctypes.c_uint32]),
                     ('rig_stations', [ctypes.c_void_p, ctypes.c_int]),
                     ('rig_feed', [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]),
                     ('rig_pump', [ctypes.c_void_p])):
            getattr(L, n).argtypes = a
        L.rig_take.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
        L.rig_take.restype = ctypes.c_int
        L.rig_api.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_int]
        L.rig_api.restype = ctypes.c_int
        for n in ('rig_stops', 'rig_txdropped'):
            getattr(L, n).argtypes = [ctypes.c_void_p]
            getattr(L, n).restype = ctypes.c_uint
        L.rig_link_active.argtypes = [ctypes.c_void_p]
        L.rig_link_active.restype = ctypes.c_int
        self.L = L


# ───────────────────────── العالم ─────────────────────────
class Scene:
    """عوائق ثابتة بإحداثيات سم: x يمين ، y أمام (الروبوت يبدأ عند 0,0 ويواجه +y)"""
    def __init__(self, name='room'):
        self.segs, self.circles = [], []
        if name == 'room':
            self.segs += [(-300, 140, 300, 140),          # جدار أمامي على 140 سم
                          (-120, 0, -120, 200), (150, -50, 150, 200)]   # جداران جانبيان
            self.circles += [(55, 60, 14)]                # صندوق على اليمين الأمامي
        elif name == 'open':
            pass
        elif name == 'close':
            self.segs += [(-300, 30, 300, 30)]           # جدار قريب جدًا (30 سم)
        self.name = name

    def cast(self, x, y, dx, dy, maxd=200.0):
        best = maxd
        for (x1, y1, x2, y2) in self.segs:
            ex, ey = x2 - x1, y2 - y1
            den = dx * ey - dy * ex
            if abs(den) < 1e-9:
                continue
            t = ((x1 - x) * ey - (y1 - y) * ex) / den
            u = ((x1 - x) * dy - (y1 - y) * dx) / den
            if t > 1.0 and 0 <= u <= 1 and t < best:
                best = t
        for (cx, cy, r) in self.circles:
            fx, fy = x - cx, y - cy
            b = fx * dx + fy * dy
            c = fx * fx + fy * fy - r * r
            disc = b * b - c
            if disc >= 0:
                t = -b - math.sqrt(disc)
                if t > 1.0 and t < best:
                    best = t
        return best


class Rig:
    K_TURN = 0.75        # درجة/ثانية لكل وحدة فرق PWM بين العجلتين
    K_FWD = 0.22         # سم/ثانية لكل وحدة PWM

    def __init__(self, elf=None, scene='room', sanitize=None, speed=1.0):
        self.elf = elf or DEFAULT_ELF
        self.speed = speed
        self.scene = Scene(scene)
        self.lib = BridgeLib(build_lib(sanitize)).L
        self.h = ctypes.c_void_p(self.lib.rig_new())
        self.slock = threading.RLock()
        self.running = False
        self.thread = None
        self.pose = [0.0, 0.0, 0.0]          # x ، y ، اتجاه (درجات ، + يمين)
        self.head = 90.0
        self.wheels = (0, 0, 0)
        self.sim = None
        self.cut_uno = False                 # قطع الرابط مع الأردوينو (يحاكي سلكًا مفكوكًا أو مفتاح Upload)
        self.rx_total = 0
        self.tx_total = 0
        self.tx_log = []
        self.max_fifo = 0
        self._start_sim()

    def _start_sim(self):
        if self.sim:
            self.sim.close()
        self.sim = Sim(self.elf, watch=('B2',))
        self.sim.run(1500)                   # معايرة الجيرو والإقلاع
        self.rx_idx = len(self.sim.rx)       # تجاهل ما صدر أثناء الإقلاع
        self.pin_idx = len(self.sim.pins)
        self.rise = None
        self.t_ms = int(self.sim.t_us / 1000)
        self.lib.rig_set_time(self.h, self.t_ms)

    def reset_uno(self):
        """أردوينو جديد تمامًا (ذاكرة EEPROM فارغة): كل معاملاته بالقيم الافتراضية والقراءات تتوقف حتى يعيد التطبيق تفعيلها"""
        with self.slock:
            self._start_sim()

    def reboot_uno(self):
        """إطفاء وتشغيل الأردوينو نفسه (تبقى ذاكرة EEPROM ، كأن البطارية فُصلت ثم أُعيدت)"""
        with self.slock:
            self.sim.reset()
            self.sim.run(1500)
            self.rx_idx = len(self.sim.rx)
            self.pin_idx = len(self.sim.pins)
            self.t_ms = int(self.sim.t_us / 1000)
            self.lib.rig_set_time(self.h, self.t_ms)

    # ── خيط الحلقة: يقدّم الزمن المحاكى بسرعة الزمن الحقيقي ──
    def start(self):
        self.running = True
        self.t0_wall = time.monotonic()
        self.t0_sim = self.sim.t_us
        self.thread = threading.Thread(target=self._loop, daemon=True)
        self.thread.start()

    def stop(self):
        self.running = False
        if self.thread:
            self.thread.join(2)
        with self.slock:
            if self.sim:
                self.sim.close()
                self.sim = None
        self.lib.rig_free(self.h)

    def _loop(self):
        # يعيد ضبط المرجع إن أُعيد تشغيل الأردوينو
        while self.running:
            with self.slock:
                if self.sim is None:
                    break
                target = self.t0_sim + (time.monotonic() - self.t0_wall) * 1e6 * self.speed
                if self.sim.t_us > target + 200000:      # سبقنا الزمن الحقيقي بعد إعادة التشغيل
                    self.t0_wall = time.monotonic()
                    self.t0_sim = self.sim.t_us
                    target = self.t0_sim
                n = 0
                while self.sim.t_us + 10000 <= target and n < 30:
                    self._step(10)
                    n += 1
            time.sleep(0.003)

    def _sonar_cm(self):
        h = math.radians(self.pose[2])
        fx, fy = math.sin(h), math.cos(h)           # أمام
        rx, ry = math.cos(h), -math.sin(h)          # يمين
        th = math.radians(self.head)
        dx, dy = math.cos(th) * rx + math.sin(th) * fx, math.cos(th) * ry + math.sin(th) * fy
        d = self.scene.cast(self.pose[0], self.pose[1], dx, dy, 200.0)
        return int(round(d))

    def _read_servo(self):
        pins = self.sim.pins
        for (t, pin, lv) in pins[self.pin_idx:]:
            if pin != 'B2':
                continue
            if lv:
                self.rise = t
            elif self.rise is not None:
                w = (t - self.rise) / 1000.0          # الحاضنة تطبع الزمن بالنانوثانية → ميكروثانية
                if 400 < w < 2700:
                    self.head = max(0.0, min(180.0, (w - 544) / (2400 - 544) * 180))
                self.rise = None
        self.pin_idx = len(pins)

    def _step(self, ms):
        s = self.sim
        st, l, r = motors(s.regs())
        self.wheels = (st, l, r)
        rate = self.K_TURN * (l - r) if st else 0.0
        vel = self.K_FWD * (l + r) / 2.0 if st else 0.0
        s.gyro(int(round(-rate * 32)))
        s.sonar(self._sonar_cm())
        s.run(ms)
        dt = ms / 1000.0
        hh = math.radians(self.pose[2])
        self.pose[0] += vel * dt * math.sin(hh)
        self.pose[1] += vel * dt * math.cos(hh)
        self.pose[2] += rate * dt
        self._read_servo()
        # UART: الأردوينو ← الجسر
        new = s.rx[self.rx_idx:]
        self.rx_idx = len(s.rx)
        self.t_ms = int(s.t_us / 1000)
        self.lib.rig_set_time(self.h, self.t_ms)
        if new and not self.cut_uno:
            data = bytes(b for _, b in new)
            self.rx_total += len(data)
            self.lib.rig_feed(self.h, data, len(data))
        self.lib.rig_pump(self.h)
        buf = ctypes.create_string_buffer(512)
        n = self.lib.rig_take(self.h, buf, 512)
        if n:
            data = buf.raw[:n]
            self.tx_total += n
            self.tx_log.append((self.t_ms, data))
            if len(self.tx_log) > 400:
                del self.tx_log[:200]
            if not self.cut_uno:
                s.tx(data)

    # ── واجهة HTTP للجسر ──
    def api(self, body, since):
        out = ctypes.create_string_buffer(1280)
        n = self.lib.rig_api(self.h, body, len(body), since, out, 1280)
        return out.raw[:n] if n > 0 else None

    def state(self):
        return {'t_ms': self.t_ms, 'pose': [round(v, 1) for v in self.pose], 'head': round(self.head, 1),
                'wheels': self.wheels, 'stops': self.lib.rig_stops(self.h), 'link': self.lib.rig_link_active(self.h),
                'rx': self.rx_total, 'tx': self.tx_total, 'txdrop': self.lib.rig_txdropped(self.h)}


# ───────────────────────── الويب ─────────────────────────
def load_page_gz():
    """يقرأ مصفوفة app_page.h الحقيقية (ما سيُرفع إلى ESP32) ويعيدها بايتات"""
    txt = open(os.path.join(ESP, 'app_page.h'), encoding='utf-8').read()
    body = txt[txt.index('app_page_html_gz[]'):]
    body = body[body.index('{') + 1: body.index('};')]
    return bytes(int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', body))


class Web:
    def __init__(self, rig, port=8080, stream_port=8081, latency=(3, 12)):
        self.rig, self.port, self.sport, self.latency = rig, port, stream_port, latency
        self.page_gz = load_page_gz()
        self.cam_q = 1
        self.api_hits = 0
        self.stall = 0.0                 # ثوانٍ: يؤخّر كل ردود API (يحاكي ضعف Wi-Fi)
        self.drop_api = False            # يرفض الاتصال بـ API (يحاكي انقطاع Wi-Fi)
        self.stream_clients = 0
        self.stream_frames = 0
        web = self

        class H(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'
            def log_message(self, *a): pass

            def _send(self, code, body=b'', ctype='text/plain', extra=None):
                self.send_response(code)
                self.send_header('Content-Type', ctype)
                self.send_header('Content-Length', str(len(body)))
                for k, v in (extra or {}).items():
                    self.send_header(k, v)
                self.end_headers()
                if body:
                    self.wfile.write(body)

            def _api(self, body):
                if web.drop_api:
                    self.close_connection = True
                    try:
                        self.connection.shutdown(socket.SHUT_RDWR)
                    except Exception:
                        pass
                    return
                lat = random.uniform(*web.latency) / 1000.0
                time.sleep(lat + web.stall)
                q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
                since = int(q.get('s', ['0'])[0] or 0)
                web.api_hits += 1
                out = web.rig.api(body, since)
                if out is None:
                    self._send(500)
                else:
                    self._send(200, out, 'text/plain', {'Cache-Control': 'no-store', 'Access-Control-Allow-Origin': '*'})

            def do_GET(self):
                p = urllib.parse.urlparse(self.path).path
                if p in ('/', '/index.html'):
                    self._send(200, web.page_gz, 'text/html; charset=utf-8', {'Content-Encoding': 'gzip', 'Cache-Control': 'no-cache'})
                elif p == '/api/x':
                    self._api(b'')
                elif p == '/api/cam':
                    q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
                    try:
                        v = int(q.get('q', ['-1'])[0])
                    except ValueError:
                        v = -1
                    if 0 <= v <= 3:
                        web.cam_q = v
                        self._send(200, b'ok', 'text/plain', {'Access-Control-Allow-Origin': '*'})
                    else:
                        self._send(400, b'q must be 0..3')
                elif p == '/favicon.ico':
                    self._send(204)
                else:
                    self._send(404, b'not found')

            def do_POST(self):
                p = urllib.parse.urlparse(self.path).path
                n = int(self.headers.get('Content-Length') or 0)
                if n > 256:
                    self._send(400, b'body too large'); self.close_connection = True; return
                body = self.rfile.read(n) if n else b''
                if p == '/api/x':
                    self._api(body)
                else:
                    self._send(404)

        class Srv(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True
            allow_reuse_address = True
            request_queue_size = 16

        self.srv = Srv(('127.0.0.1', port), H)

        class HS(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'
            def log_message(self, *a): pass

            def do_GET(self):
                if urllib.parse.urlparse(self.path).path != '/stream':
                    self.send_response(404); self.send_header('Content-Length', '0'); self.end_headers(); return
                web.stream_clients += 1
                try:
                    self.send_response(200)
                    self.send_header('Content-Type', 'multipart/x-mixed-replace;boundary=123456789000000000000987654321')
                    self.send_header('Access-Control-Allow-Origin', '*')
                    self.end_headers()
                    i = 0
                    while web.rig.running:
                        jpg = web.frame_jpeg(i)
                        self.wfile.write(b'--123456789000000000000987654321\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n' % len(jpg))
                        self.wfile.write(jpg); self.wfile.write(b'\r\n')
                        web.stream_frames += 1
                        i += 1
                        time.sleep(0.1)
                except Exception:
                    pass
                finally:
                    web.stream_clients -= 1

        self.ssrv = Srv(('127.0.0.1', stream_port), HS)

    def frame_jpeg(self, i):
        try:
            from PIL import Image, ImageDraw
        except ImportError:
            raise SystemExit('pip install pillow')
        W, H = (320, 240) if self.cam_q == 0 else (400, 296) if self.cam_q == 1 else (640, 480)
        im = Image.new('RGB', (W, H), (60, 70, 90))
        d = ImageDraw.Draw(im)
        for y in range(H // 2, H):                        # أرضية متدرّجة
            c = 90 + int(80 * (y - H // 2) / (H // 2))
            d.line([(0, y), (W, y)], fill=(c, c - 10, c - 30))
        for k in range(-6, 7):                           # خطوط منظور الأرضية
            d.line([(W // 2 + k * 8, H // 2), (W // 2 + k * W // 5, H)], fill=(120, 110, 95))
        x = int((W / 2) + (W / 3) * math.sin(i / 14.0))
        d.rectangle([x - 22, H // 2 - 30, x + 22, H // 2 + 20], fill=(210, 90, 70))
        d.text((8, 8), 'RIG CAM q=%d  #%d  head=%d' % (self.cam_q, i, int(self.rig.head)), fill=(255, 255, 255))
        b = io.BytesIO()
        im.save(b, 'JPEG', quality=70)
        return b.getvalue()

    def start(self):
        for s in (self.srv, self.ssrv):
            threading.Thread(target=s.serve_forever, daemon=True).start()

    def stop(self):
        for s in (self.srv, self.ssrv):
            s.shutdown(); s.server_close()


if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=8080)
    ap.add_argument('--scene', default='room')
    a = ap.parse_args()
    rig = Rig(scene=a.scene)
    rig.start()
    web = Web(rig, a.port, a.port + 1)
    web.start()
    print('rig ready: http://127.0.0.1:%d/  (stream :%d)' % (a.port, a.port + 1), flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass
