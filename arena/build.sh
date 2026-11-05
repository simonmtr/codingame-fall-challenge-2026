#!/bin/sh
# Build the arena (tournament runner + dashboard server). Run: arena/arena, then open http://127.0.0.1:8787
cd "$(dirname "$0")" && c++ -std=c++17 -O2 -Wall -Wno-sign-compare -Wno-unused-result -pthread -o arena arena.cpp -lcurl
