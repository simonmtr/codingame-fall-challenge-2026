#!/bin/sh
# Arena CPU governor: every 30 s sets the arena's jobs so the whole machine stays near a CPU budget.
#   other = CPU (in cores) used by everything except the arena (batch runs, compiles, agents' tools)
#   jobs  = clamp(BUDGET - other, MIN, MAX)
# A macOS thermal/performance warning or CPU speed limit < 100 (pmset -g therm, no sudo) lowers BUDGET by 2 for 15 min.
# On demand: games run only while an active strategy still needs them (fewer than NEED_MIN rated games, or within
# z < 2 of the leader / of #2 for the leader, up to NEED_MAX games); otherwise jobs = 0 (not Pause: the pause flag
# would also block batch runs and the poller). The arena already schedules the strategy with the fewest games first.
# Every 5 min it also runs tools/auto_ship.py (ships to CodinGame when worth it; rules in that file; kill switch
# arena/data/NO_AUTOSHIP; log arena/autoship.log).
# Usage: tools/arena_governor.sh [BUDGET=6] [MIN=1] [MAX=8]   Log: arena/governor.log   Stop: pkill -f arena_governor.sh
BUDGET=${1:-6}; MIN=${2:-1}; MAX=${3:-8}; URL=http://127.0.0.1:8787/api/config
NEED_MIN=${NEED_MIN:-1500}; NEED_MAX=${NEED_MAX:-6000}
hotUntil=0; last=-1; tick=0
needy() {  # number of active strategies that still need games
  curl -s http://127.0.0.1:8787/api/ratings | NEED_MIN=$NEED_MIN NEED_MAX=$NEED_MAX python3 -c '
import json, math, os, sys
lo, hi = int(os.environ["NEED_MIN"]), int(os.environ["NEED_MAX"])
try: rows = [r for r in json.load(sys.stdin)["rows"] if r["ok"] and not r["retired"]]
except Exception: print(1); sys.exit()
rated = sorted([r for r in rows if r["g"] > 0], key=lambda r: -r["elo"])
def z(a, b): return abs(a["elo"] - b["elo"]) / max(1e-9, math.hypot(a["se"], b["se"]))
n = 0
for r in rows:
    if r["g"] < lo: n += 1; continue
    if r["g"] >= hi or len(rated) < 2: continue
    ref = rated[1] if r is rated[0] else rated[0]
    if z(r, ref) < 2: n += 1
print(n)'
}
while true; do
  now=$(date +%s)
  t=$(pmset -g therm 2>/dev/null)
  hot=0
  echo "$t" | grep -q 'warning level' && ! echo "$t" | grep -q 'No thermal warning' && hot=1
  echo "$t" | grep -q 'performance warning level' && ! echo "$t" | grep -q 'No performance warning' && hot=1
  lim=$(echo "$t" | awk -F= '/CPU_Speed_Limit/{gsub(/ /,"",$2); print $2}')
  [ -n "$lim" ] && [ "$lim" -lt 100 ] && hot=1
  [ $hot = 1 ] && hotUntil=$((now + 900))
  b=$BUDGET; [ $now -lt $hotUntil ] && b=$((BUDGET - 2))
  # CPU of non-arena processes, in whole cores (ps %cpu: 100 = one core)
  other=$(ps -A -o %cpu=,comm= | awk '$2 !~ /arena\/arena$/ && $2 !~ /\/arena$/ {s += $1} END {printf "%d", (s + 50) / 100}')
  jobs=$((b - other)); [ $jobs -lt $MIN ] && jobs=$MIN; [ $jobs -gt $MAX ] && jobs=$MAX
  need=$(needy); [ "${need:-1}" = 0 ] && jobs=0
  if [ $jobs != $last ]; then
    curl -s -X POST -d "jobs=$jobs" $URL >/dev/null && echo "$(date '+%F %T') other=${other} budget=${b} hot=${hot} need=${need} -> jobs $jobs"
    last=$jobs
  fi
  tick=$((tick + 1)); [ $((tick % 10)) = 0 ] && python3 "$(dirname "$0")/auto_ship.py" >/dev/null 2>&1
  sleep 30
done
