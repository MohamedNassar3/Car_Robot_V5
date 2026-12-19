#!/bin/bash
# كل اختبارات «المنضدة الافتراضية» لبرنامج الأردوينو (البرنامج الحقيقي داخل محاكي ATmega328P).
# التشغيل:  ./run_all.sh            (يختبر آخر بناء من PlatformIO ، أو النسخة الجاهزة في uno/firmware)
#           ELF=/path/firmware.elf ./run_all.sh
cd "$(dirname "$0")"
python3 -c "import simlib; simlib.ensure_harness()" || exit 1
tot=0
for t in t1 t2 t3 t4 t5 t6 t7 t8 t9 t10 t11 t12; do
  out=$(python3 $t.py 2>&1); echo "$out" | grep -E "FAIL|Traceback|Error" ; r=$(echo "$out" | grep RESULT); echo "$t: $r"
  f=$(echo "$r" | sed -n 's/.* \([0-9]*\) failed.*/\1/p'); tot=$((tot + ${f:-1}))
done
echo "TOTAL FAILURES: $tot"
[ $tot -eq 0 ]
