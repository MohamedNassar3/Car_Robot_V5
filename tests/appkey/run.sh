#!/bin/bash
# اختبارات مفتاح التطبيق app_key.h (نفس الملف الذي يُرفع إلى ESP32) على الكمبيوتر ، مع كاشفَي أخطاء الذاكرة والسلوك غير المعرَّف.
# يحتاج: g++ (أوبونتو/دبيان أو WSL)
cd "$(dirname "$0")"
g++ -std=gnu++11 -O1 -Wall -Wextra -fsanitize=address,undefined -I../../esp32cam/NASSAR_CAR_ESP32 test_appkey.cpp -o test_appkey && ./test_appkey
