#!/bin/bash
# كل اختبارات صفحة التحكم بالتتابع: متصفح Chromium حقيقي + الجسر الحقيقي (bridge_core.h) + برنامج الأردوينو الحقيقي في المحاكي.
# يحتاج: python3 و node و g++ وما تحتاجه اختبارات uno-sim ، ثم:  pip install playwright && python3 -m playwright install chromium
# السجلات في logs/ واللقطات في shots/
cd "$(dirname "$0")"
L=${LOGDIR:-logs}
mkdir -p "$L"
rc=0
run() { echo "=== $*"; "$@" > "$L/$(echo "$*" | tr ' /=' '___').log" 2>&1; r=$?; tail -3 "$L/$(echo "$*" | tr ' /=' '___').log" | grep -E "RESULT|issues|DONE" ; echo "exit=$r"; [ $r -ne 0 ] && rc=1; }
run env UI_LANG=en python3 e2e_smoke.py
run env UI_LANG=ar python3 e2e_smoke.py
run env UI_LANG=en python3 e2e_full.py
run env UI_LANG=ar python3 e2e_full.py
run python3 e2e_lang.py
run env UI_LANG=en python3 layout_audit.py
run env UI_LANG=ar python3 layout_audit.py
run env UI_LANG=en python3 leak_audit.py
run env UI_LANG=ar python3 leak_audit.py
echo "ALL-UI rc=$rc"
exit $rc
