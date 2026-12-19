#!/bin/bash
# اختبارات تقاسم إطارات الفيديو stream_core.h (نفس الملف الذي يُرفع إلى ESP32) على الكمبيوتر ، مع كاشفَي أخطاء الذاكرة والسلوك غير المعرَّف.
# يحتاج: g++ (أوبونتو/دبيان أو WSL)
cd "$(dirname "$0")"
g++ -std=gnu++11 -O1 -Wall -Wextra -pthread -fsanitize=address,undefined -I../../esp32cam/NASSAR_CAR_ESP32 test_stream.cpp -o test_stream && ./test_stream
