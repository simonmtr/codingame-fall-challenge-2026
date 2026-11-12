#!/bin/sh
# Historical: inline sim/engine.h into bot2.cpp -> submit.cpp (single file for CodinGame). Later bots use tools/inline.py.
cd "$(dirname "$0")/.."
{ sed -e '/#pragma once/d' sim/engine.h; sed -e '/#include "..\/sim\/engine.h"/d' "${1:-versions/bot2.cpp}"; } > submit.cpp
