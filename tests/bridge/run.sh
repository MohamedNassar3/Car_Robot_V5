#!/bin/bash
# اختبارات منطق الجسر bridge_core.h (نفس الملف الذي يُرفع إلى ESP32) على الكمبيوتر ، مع كاشفَي أخطاء الذاكرة والسلوك غير المعرَّف.
# يحتاج: g++ (أوبونتو/دبيان أو WSL)
cd "$(dirname "$0")"
g++ -std=gnu++11 -Wall -Wextra -fsanitize=address,undefined -I../../esp32cam/NASSAR_CAR_ESP32 test_core.cpp -o test_core && ./test_core
