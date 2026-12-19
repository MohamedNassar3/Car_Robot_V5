---
title: YAYA_SENO Robot Car
emoji: 🤖
colorFrom: purple
colorTo: green
sdk: static
app_file: index.html
pinned: false
short_description: Drive a camera robot car in a simulated room
---

# YAYA_SENO robot car: interactive demo

Drive a simulated camera car from the same web page that runs on the real robot. The phone screen drives, the laptop screen only watches.

- **Avoid obstacles**: the car drives itself, and the phone draws a map of the room from the sonar and the gyro.
- **Faces**: names above the two children it knows, and "Who is this?" above the visitor.
- **Line following, following a person, five dances and a sonar sweep.**
- **Photos and video** from either screen are saved to your device.
- English and Arabic.

## What is real here

`app.html` is the page stored on the robot's camera board. The build changes two things in it: a short script (`shim.js`) sends its network calls to a simulator, and family pictures come from the tab's memory. The map is built by a JavaScript copy of the robot's own map code.

The room, the video and the people are invented. Face recognition does not run in this demo: the simulator knows who sits where. On the real car an ESP32-S3 does it on the board, from the camera picture.

Everything runs in your browser. Nothing is uploaded.

## The real car

An Arduino Uno drives the motors, sonar, gyro, line sensors and lights. An ESP32-S3 camera board serves the page, the shared video, the face recognition and the room map over the car's own Wi-Fi. An Android app holds the key that allows driving.

REPO_LINE
The code is published for reading. No licence is granted, and all rights are reserved.
