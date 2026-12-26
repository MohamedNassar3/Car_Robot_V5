# -*- coding: utf-8 -*-
"""
pio_face_models.py — يعمل قبل كل بناء (extra_scripts). في بيئة فيها  custom_face_ai = yes  يفعل ما يلي ،
وفي غيرها يكتفي بإخراج مكتبتَي الوجوه من البناء (lib_ignore) فيُبنى البرنامج بدونهما.

يجهّز «ذكاء الوجوه» للوحة ESP32-S3:
  1) يحزم نماذج Espressif الجاهزة من lib/ في ملفين بصيغة PDL3 (صيغة ESP-DL 3.3 ، مع بصمة SHA-256)
     كما يفعل سكربت ESP-DL الرسمي pack_espdl_models.py تمامًا:
       human_face_detect.espdl  = كاشف الوجوه (MSR + MNP ، نحو 190 كيلوبايت)
       human_face_feat.espdl    = بصمة الوجه للتعرّف (MFN ، نحو 1.3 ميغابايت)
     الملفان في مجلد البناء (.pio/build/<البيئة>/face) ، ولا يُعاد حزمهما إن لم تتغيّر النماذج.
  2) يعرّف للمترجم:
       NASSAR_FACE_AI=1                     يفعّل كود الوجوه (face_glue.cpp)
       NASSAR_FACE_DET_PACK / _FEAT_PACK    مسارا الملفين ، يضمّهما face_glue.cpp إلى البرنامج (.incbin)
       CONFIG_*                             قيم Kconfig التي يقرؤها كود المكوّنين (النماذج في الفلاش مع البرنامج)
لا يحتاج أي برنامج إضافي: يعمل ببايثون الذي يأتي مع PlatformIO.
"""
import hashlib
import os
import struct
import sys

Import("env")  # noqa: F821 — يوفّره PlatformIO (SCons)

for _stream in (sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(errors="replace")
    except (AttributeError, ValueError):
        pass

PDL3_HEADER = 60  # "PDL3" + الإصدار (16) + الحجم (4) + SHA-256 (32) + عدد النماذج (4)
PDL3_SHA_AT = 24
PACK_VERSION = "nassar-1"


def _read_model(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"EDL2":
        raise RuntimeError("%s: not an EDL2 model" % path)
    if len(data) % 16:
        data += b"\0" * (16 - len(data) % 16)
    return data


def pack_pdl3(model_paths, out_path):
    """نسخة مطابقة لـ pack_models_pdl3 في esp-dl/fbs_loader/pack_espdl_models.py (الإصدار 3.3.13 ، وهي كما هي في 3.3.17)"""
    names = [os.path.basename(p) for p in sorted(model_paths)]
    bins = [_read_model(p) for p in sorted(model_paths)]
    n = len(names)
    name_off = PDL3_HEADER + n * 12
    name_len = sum(len(x) for x in names)
    data_off = (name_off + name_len + 15) & ~15
    entries, cur_name, cur_data = b"", name_off, data_off
    for name, data in zip(names, bins):
        entries += struct.pack("<III", cur_data, cur_name, len(name))
        cur_name += len(name)
        cur_data += len(data)
    size = data_off + sum(len(b) for b in bins)
    head = b"PDL3" + PACK_VERSION.encode("ascii").ljust(16, b"\0") + struct.pack("<I", size)
    head += b"\0" * 32 + struct.pack("<I", n)
    out = bytearray(head + entries + "".join(names).encode("ascii") + b"\0" * (data_off - name_off - name_len))
    for data in bins:
        out += data
    assert len(out) == size, "PDL3 layout mismatch"
    out[PDL3_SHA_AT:PDL3_SHA_AT + 32] = hashlib.sha256(bytes(out)).digest()
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    tmp = out_path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(out)
    os.replace(tmp, out_path)
    return size


def _fresh(out_path, inputs):
    if not os.path.isfile(out_path):
        return False
    t = os.path.getmtime(out_path)
    return all(os.path.getmtime(p) <= t for p in inputs)


FACE_LIBS = ("human_face_detect", "human_face_recognition", "esp-dl")


def _skip_face_libs():
    # بلا ذكاء الوجوه لا تُترجم مكتبتا lib/ أصلًا (تحتاجان قيم CONFIG_* أعلاه).
    # مكتشف المكتبات في PlatformIO لا يقرأ #if في face_glue.cpp ، فنضيفهما إلى lib_ignore للبيئة الحالية.
    config = env.GetProjectConfig()  # noqa: F821
    section = "env:" + env["PIOENV"]  # noqa: F821
    ignored = list(config.get(section, "lib_ignore", []))
    missing = [name for name in FACE_LIBS if name not in ignored]
    if missing:
        config.set(section, "lib_ignore", ignored + missing)


def _face_models():
    if env.GetProjectOption("custom_face_ai", "no").strip().lower() not in ("yes", "1", "true"):  # noqa: F821
        _skip_face_libs()
        return
    project = env.subst("$PROJECT_DIR")  # noqa: F821
    out_dir = os.path.join(env.subst("$BUILD_DIR"), "face")  # noqa: F821
    det_dir = os.path.join(project, "lib", "human_face_detect", "models", "s3")
    feat_dir = os.path.join(project, "lib", "human_face_recognition", "models", "s3")
    packs = (
        ("NASSAR_FACE_DET_PACK", os.path.join(out_dir, "human_face_detect.espdl"),
         [os.path.join(det_dir, "human_face_detect_msr_s8_v1.espdl"),
          os.path.join(det_dir, "human_face_detect_mnp_s8_v1.espdl")]),
        ("NASSAR_FACE_FEAT_PACK", os.path.join(out_dir, "human_face_feat.espdl"),
         [os.path.join(feat_dir, "human_face_feat_mfn_s8_v1.espdl")]),
    )
    defines = [("NASSAR_FACE_AI", 1)]
    total = 0
    for macro, out_path, inputs in packs:
        missing = [p for p in inputs if not os.path.isfile(p)]
        if missing:
            print("NASSAR face AI: ERROR -> model file missing: %s" % missing[0])
            env.Exit(1)  # noqa: F821
            return
        if not _fresh(out_path, inputs):
            pack_pdl3(inputs, out_path)
        size = os.path.getsize(out_path)
        total += size
        # مسار بشرطات أمامية: يقبله المجمّع في ويندوز ولينكس ، ولا يحتاج تهريبًا داخل نص C
        defines.append((macro, env.StringifyMacro(out_path.replace("\\", "/"))))  # noqa: F821
        defines.append((macro + "_SIZE", size))  # يتغيّر إن تغيّر النموذج ، فيعاد تجميع face_glue.cpp
    defines += [
        # human_face_detect: كاشف MSR+MNP مضمَّن في البرنامج (flash rodata)
        ("CONFIG_FLASH_HUMAN_FACE_DETECT_MSRMNP_S8_V1", 1),
        ("CONFIG_HUMAN_FACE_DETECT_MSRMNP_S8_V1", 1),
        ("CONFIG_DEFAULT_HUMAN_FACE_DETECT_MODEL", 0),
        ("CONFIG_HUMAN_FACE_DETECT_MODEL_IN_FLASH_RODATA", 1),
        ("CONFIG_HUMAN_FACE_DETECT_MODEL_LOCATION", 0),
        # human_face_recognition: بصمة MFN مضمَّنة في البرنامج
        ("CONFIG_FLASH_HUMAN_FACE_FEAT_MFN_S8_V1", 1),
        ("CONFIG_HUMAN_FACE_FEAT_MFN_S8_V1", 1),
        ("CONFIG_DEFAULT_HUMAN_FACE_FEAT_MODEL", 0),
        ("CONFIG_HUMAN_FACE_FEAT_MODEL_IN_FLASH_RODATA", 1),
        ("CONFIG_HUMAN_FACE_FEAT_MODEL_LOCATION", 0),
    ]
    env.Append(CPPDEFINES=defines)  # noqa: F821
    print("NASSAR face AI: on, models %d bytes" % total)


_face_models()
