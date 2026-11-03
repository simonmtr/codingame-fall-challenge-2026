#!/bin/sh
# Inline sim/engine.h into bot2.cpp -> submit.cpp (single file for CodinGame)
cd "$(dirname "$0")"
{ sed -e '/#pragma once/d' sim/engine.h; sed -e '/#include "sim\/engine.h"/d' "${1:-bot2.cpp}"; } > submit.cpp
