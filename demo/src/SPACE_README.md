---
title: YAYA_SENO Robot Car
emoji: 🤖
colorFrom: purple
colorTo: green
sdk: static
app_file: index.html
pinned: false
short_description: Drive a robot car that maps its room, in your browser
tags:
  - robotics
  - esp32
  - arduino
  - simulation
  - obstacle-avoidance
---

# Meet YAYA_SENO, the robot car you can drive right now

**A little robot car with a big personality. You don't need the robot to play with it.**

The phone on the left drives. The laptop beside it watches the same live video. Below them is the room, with one small car waiting for you to take the wheel. Drag the stick, or use the arrow keys, and go.

## Six things to try

1. **Let it explore.** Press *Avoid obstacles*: the car drives itself while the phone draws a map of the room.
2. **Introduce it to people.** Press *Look at the next person*: it greets Sara and Omar by name, and asks who the visitor is.
3. **Make it dance.** Five routines with lights, and the phone plays the music.
4. **Play follow the leader.** Press *Follow someone*, then drag Omar around the room.
5. **Put it on the line.** Press *Follow the line* and watch it go round the black circle.
6. **Be the camera crew.** Take a photo or record a video from either screen. It is saved to your device.

Everything works in English and Arabic.

## What is real here

`app.html` is the page stored on the robot's camera board. The build changes two things in it: a short script (`shim.js`) sends its network calls to a simulator, and family pictures come from the tab's memory. The map is built by a JavaScript copy of the robot's own map code.

The room, the video and the people are invented. Face recognition does not run in this demo: the simulator knows who sits where. On the real car an ESP32-S3 does it on the board, from the camera picture.

Everything runs in your browser. Nothing is uploaded.

## The real car

An Arduino Uno drives the motors, sonar, gyro, line sensors and lights. An ESP32-S3 camera board serves the page, the shared video, the face recognition and the room map over the car's own Wi-Fi. An Android app holds the key that allows driving.

REPO_LINE
The code is published for reading. No licence is granted, and all rights are reserved.
