#!/bin/sh
# Smoke test: <bot> plays one map from both seats against <opponent> in the local simulator (Gold rules, one game at a
# time) and must finish both games without a crash or a timeout. Usage: tools/smoke_test.sh <bot> <opponent>
# Called by `make smoke`, which builds both executables and sim/sim first.
set -eu
cd "$(dirname "$0")/.."
BOT=$1
OPP=$2
out=$(LEAGUE=3 SIM_JOBS=1 sim/sim "./$BOT" "./$OPP" 2 2>&1)
echo "$out"
if echo "$out" | grep -q "timeout/crash"; then
    echo "smoke test FAILED: a bot crashed or timed out" >&2
    exit 1
fi
games=$(echo "$out" | grep -cE "(^| )game [0-9]+ seed " || true)
if [ "$games" -ne 2 ]; then
    echo "smoke test FAILED: expected 2 finished games, got $games" >&2
    exit 1
fi
echo "smoke test passed: 2 games, no crash or timeout"
