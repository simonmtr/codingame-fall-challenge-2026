#!/bin/sh
# Build the batch engine (all bots of batch/bots.h compiled in). Run from anywhere; the binary is batch/batch.
cd "$(dirname "$0")" && c++ -std=c++17 -O2 -march=native -pthread -Wall -Wno-sign-compare -o batch batch.cpp
