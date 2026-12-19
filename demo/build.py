#!/usr/bin/env python3
"""يبني العرض التجريبي (Hugging Face Space ثابت) في demo/space من صفحة الروبوت الحقيقية ومحاكيها.

    python demo/build.py [رابط المستودع]

لا ينشر شيئًا. الناتج أربعة ملفات: index.html (الغلاف) ، app.html (صفحة الروبوت + shim.js) ، world.js (الروبوت الافتراضي) ، README.md.
يُعاد تشغيله بعد كل تغيير في صفحة الروبوت (بعد esp32cam/app/tools/build_app.py).
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(HERE, "space")


def read(*p):
    with open(os.path.join(*p), encoding="utf-8") as f:
        return f.read()


def write(name, text):
    with open(os.path.join(OUT, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("%-11s %7d bytes" % (name, len(text.encode("utf-8"))))


def swap(text, old, new, what):
    if text.count(old) != 1:
        sys.exit("%s: expected once, found %d times (the page changed: update build.py)" % (what, text.count(old)))
    return text.replace(old, new)


def main():
    repo = sys.argv[1] if len(sys.argv) > 1 else ""
    if repo and not re.fullmatch(r"https://github\.com/[\w.-]+/[\w.-]+", repo):
        sys.exit("Not a GitHub repository address: " + repo)
    os.makedirs(OUT, exist_ok=True)

    page = read(ROOT, "esp32cam", "app", "index.html")
    page = swap(page, "<script>", "<script>\n" + read(HERE, "src", "shim.js") + "</script>\n<script>", "the page script")
    page = swap(page, "F.url = function (file) { return BASE + '/kids/' + file; };", "F.url = function (file) { return window.__demoFile(file); };", "Family.url")
    write("app.html", page)

    # mapsim.js is written for Node: give it the one Buffer feature it uses, and take its room geometry out as well
    buf = ("const Buffer = { alloc: n => { const o = new Uint8Array(n), v = new DataView(o.buffer);"
           " o.writeUInt32LE = (x, k) => v.setUint32(k, x, true); o.writeUInt16LE = (x, k) => v.setUint16(k, x, true);"
           " o.writeInt16LE = (x, k) => v.setInt16(k, x, true); return o; } };")
    write("world.js", "const MapSim = (function () {\n  const module = {}; " + buf + "\n" + read(ROOT, "tests", "page", "mapsim.js")
          + "\n  return Object.assign(module.exports, { ray, distToWall });\n})();\n\n" + read(HERE, "src", "world.js"))

    write("index.html", swap(read(HERE, "src", "index.html"), "const REPO = '';", "const REPO = '%s';" % repo, "REPO"))
    write("README.md", swap(read(HERE, "src", "SPACE_README.md"), "REPO_LINE", "Source code: %s\n" % repo if repo else "", "REPO_LINE"))


if __name__ == "__main__":
    main()
