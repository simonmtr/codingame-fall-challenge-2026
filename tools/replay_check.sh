#!/bin/bash
# Replay check: tools/replay_check.sh <game.log> <seat0 command> <seat1 command>
# Use "REPLAY" as a seat command to replay that seat's recorded commands. Compares every seat's local output
# with the log, prints the first differing turn and the local vs online final scores.
cd "$(dirname "$0")/.."
LOG="$1"; D=$(mktemp -d)
tools/replay_extract.py "$LOG" "$D"
cmd() { if [ "$1" = REPLAY ]; then echo "env REPLAY_CMDS=$D/cmds$2.txt sim/replay_bot"; else echo "$1"; fi; }
MAPFILE="$D/map.txt" TRACE="$D/local" sim/sim "$(cmd "$2" 0)" "$(cmd "$3" 1)" 1 | head -1
for p in 0 1; do
  n=$(wc -l < "$D/cmds$p.txt")
  d=$(diff <(head -n $n "$D/local.$p") "$D/cmds$p.txt" | head -1)
  m=$(wc -l < "$D/local.$p")
  if [ -z "$d" ]; then echo "seat $p: all $n turns identical"
  elif [ $((m + 1)) -eq $n ] && diff -q "$D/local.$p" <(head -n $m "$D/cmds$p.txt") >/dev/null; then
    echo "seat $p: all $m turns identical (online asked this seat for one more move before the opponent was eliminated)"; else
    t=$(echo "$d" | grep -oE '^[0-9]+' | head -1); echo "seat $p: first difference at turn $t"
    echo "  local : $(sed -n "${t}p" "$D/local.$p" | cut -c1-150)"; echo "  online: $(sed -n "${t}p" "$D/cmds$p.txt" | cut -c1-150)"; fi
done
