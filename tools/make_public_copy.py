#!/usr/bin/env python3
"""يصنع نسخة من المشروع صالحة للنشر (GitHub وغيره) في مجلد جديد خارج المشروع ، ثم يفحصها بايتًا ببايت.

    python tools/make_public_copy.py C:/path/YAYA_SENO_PUBLIC

لا ينشر شيئًا ولا يتصل بالإنترنت. يترك خارج النسخة: كلمة سر الشبكة (يضع بدلها كلمة مؤقتة) ، ومفتاح توقيع التطبيق ،
وملف APK وبرامج الكاميرا الجاهزة (كلمة السر داخلها) ، ونواتج البناء والاختبارات. وإن بقي في النسخة أي سرّ أو مسار من هذا الحاسوب
يذكر الملف (بلا السرّ نفسه) ويحذف النسخة ويخرج بخطأ.
"""
import hashlib, os, re, shutil, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AP_H = "esp32cam/NASSAR_CAR_ESP32/CameraWebServer_AP.h"
PLACEHOLDER = "change-this-password"
SKIP_DIRS = {".pio", ".gradle", "build", "__pycache__", ".git", ".idea", "node_modules"}
SKIP = {"android/keystore", "android/local.properties", "android/NASSAR_CAR.apk", "esp32cam/firmware",
        "tests/page/out", "demo/out", "demo/space", "tests/app/logs", "tests/app/shots", "tests/uno-sim/harness"}
SKIP_EXT = (".exe", ".pdb", ".log", ".apk", ".jks", ".keystore", ".pyc", ".bak")
VSCODE_KEEP = {"extensions.json"}


def read(rel):
    with open(os.path.join(ROOT, rel), "rb") as f:
        return f.read()


def secrets():
    pw = re.search(rb'#define\s+AP_PASSWORD\s+"([^"]*)"', read(AP_H)).group(1)
    out = {}
    if pw and pw.decode() != PLACEHOLDER:
        key = hashlib.sha256(b"NASSAR_CAR app key v1|" + pw).digest()[:16]
        out.update({"Wi-Fi password": pw, "app key": key.hex().encode(), "app key (raw)": key})
    try:
        for line in read("android/keystore/keystore.properties").decode("utf-8", "replace").splitlines():
            k, _, v = line.partition("=")
            if "assword" in k and v.strip():
                out["keystore " + k.strip()] = v.strip().encode()
    except FileNotFoundError:
        pass
    home = os.path.expanduser("~")
    for name, p in (("home folder", home), ("home folder", home.replace("\\", "/")), ("home folder", home.replace("\\", "\\\\")),
                    ("project folder", os.path.dirname(ROOT)), ("project folder", os.path.dirname(ROOT).replace("\\", "/"))):
        out[name + " path " + str(len(out))] = p.encode()
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    dst = os.path.abspath(sys.argv[1])
    if os.path.commonpath([dst, ROOT]) == ROOT if os.path.splitdrive(dst)[0].lower() == os.path.splitdrive(ROOT)[0].lower() else False:
        sys.exit("Choose a folder outside the project")
    if os.path.exists(dst):
        sys.exit("Already exists, choose a new folder: " + dst)
    n = size = 0
    for d, dirs, files in os.walk(ROOT):
        rel = os.path.relpath(d, ROOT).replace("\\", "/")
        rel = "" if rel == "." else rel + "/"
        dirs[:] = [x for x in dirs if x not in SKIP_DIRS and rel + x not in SKIP]
        for f in files:
            r = rel + f
            if r in SKIP or f.lower().endswith(SKIP_EXT) or (rel.endswith(".vscode/") and f not in VSCODE_KEEP):
                continue
            b = read(r)
            if r == AP_H:
                b = re.sub(rb'(#define\s+AP_PASSWORD\s+")[^"]*"', lambda m: m.group(1) + PLACEHOLDER.encode() + b'"', b)
            out = os.path.join(dst, r)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "wb") as o:
                o.write(b)
            n += 1
            size += len(b)
    bad = []
    sec = secrets()
    mail = re.compile(rb"[A-Za-z0-9._%+-]+@(gmail|outlook|hotmail|yahoo|icloud)\.[a-z]+", re.I)
    for d, _, files in os.walk(dst):
        for f in files:
            p = os.path.join(d, f)
            with open(p, "rb") as h:
                b = h.read()
            low = b.lower()
            r = os.path.relpath(p, dst)
            bad += [(r, k) for k, v in sec.items() if v.lower() in low or v.decode("latin-1").encode("utf-16-le").lower() in low]
            if mail.search(b):
                bad.append((r, "personal e-mail address"))
            if len(b) > 50 * 1024 * 1024:
                bad.append((r, "larger than 50 MB"))
    if bad:
        shutil.rmtree(dst)
        for r, k in bad:
            print("FOUND %s in %s" % (k, r))
        sys.exit("Not safe to publish: the copy was deleted")
    print("clean: %d files, %.1f MB, checked for %d secrets -> %s" % (n, size / 1e6, len(sec), dst))


if __name__ == "__main__":
    main()
