# Third-party code in this project

| Where | What | Licence |
|---|---|---|
| `esp32cam/NASSAR_CAR_ESP32/app_httpd.cpp`, `camera_index.h`, `camera_pins.h` | Started from Espressif's *CameraWebServer* example (the web server is now mostly rewritten; the original camera page is still at `/cam`) | Apache-2.0 for `app_httpd.cpp` (header kept in the file); the example ships with [arduino-esp32](https://github.com/espressif/arduino-esp32) (LGPL-2.1) |
| `esp32cam/lib/esp-dl/` | [ESP-DL](https://github.com/espressif/esp-dl) 3.3.17 by Espressif, ESP32-S3 parts; `library.json`, `own_headers.py` and `gen/` were added here | MIT (`LICENSE` in the folder) |
| `esp32cam/lib/human_face_detect/` | Espressif face detector 0.5.3 with its two models | MIT (`LICENSE` in the folder) |
| `esp32cam/lib/human_face_recognition/` | Espressif face recognition 0.3.4 with its model | MIT (`LICENSE` in the folder) |
| `uno/lib/Servo/` | Arduino Servo 1.3.0 | LGPL-2.1 (`LICENSE.txt` in the folder) |
| `android/gradle/wrapper/`, `gradlew`, `gradlew.bat` | Gradle wrapper | Apache-2.0 |

Built with, but not included here: Arduino core for AVR and for ESP32, ESP-IDF, PlatformIO, the Android SDK.
