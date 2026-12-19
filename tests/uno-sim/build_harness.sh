#!/bin/bash
# يبني «المنضدة الافتراضية» harness فوق محاكي المعالج simavr.
# يحتاج (أوبونتو/دبيان أو WSL على ويندوز):  sudo apt install gcc pkg-config libsimavr-dev libelf-dev
cd "$(dirname "$0")"
FLAGS=$(pkg-config --cflags --libs simavr 2>/dev/null || echo "-I/usr/include/simavr -lsimavr")
gcc -O2 -Wall -o harness harness.c $FLAGS -lelf -lm && echo "harness: OK"
