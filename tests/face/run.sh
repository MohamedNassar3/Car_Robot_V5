#!/bin/bash
# اختبارات منطق ذكاء الوجوه face_core.h (نفس الملف الذي يُرفع إلى ESP32) على الكمبيوتر ، مع كاشفَي أخطاء الذاكرة والسلوك غير المعرَّف.
# يحتاج: g++ (أوبونتو/دبيان أو WSL)
cd "$(dirname "$0")"
g++ -std=gnu++17 -O1 -Wall -Wextra -fsanitize=address,undefined -I../../esp32cam/NASSAR_CAR_ESP32 test_face.cpp -o test_face && ./test_face
