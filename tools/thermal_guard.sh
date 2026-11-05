#!/bin/sh
# Keeps the arena from overheating the laptop: every 30 s reads macOS thermal state (pmset -g therm, no sudo).
# Thermal or performance warning, or CPU speed limit < 100 -> arena jobs = LOW. No warning for 10 min -> back to HIGH.
# Usage: tools/thermal_guard.sh [HIGH=4] [LOW=2]   (stop: pkill -f thermal_guard.sh)
HIGH=${1:-4}; LOW=${2:-2}; URL=http://127.0.0.1:8787/api/config
cool=0; state=high
curl -s -X POST -d "jobs=$HIGH" $URL >/dev/null
while true; do
  t=$(pmset -g therm 2>/dev/null)
  hot=0
  echo "$t" | grep -q 'warning level' && ! echo "$t" | grep -q 'No thermal warning' && hot=1
  echo "$t" | grep -q 'performance warning level' && ! echo "$t" | grep -q 'No performance warning' && hot=1
  lim=$(echo "$t" | awk -F= '/CPU_Speed_Limit/{gsub(/ /,"",$2); print $2}')
  [ -n "$lim" ] && [ "$lim" -lt 100 ] && hot=1
  if [ $hot = 1 ]; then
    cool=0
    [ $state = high ] && { curl -s -X POST -d "jobs=$LOW" $URL >/dev/null; state=low; echo "$(date '+%F %T') hot -> jobs $LOW"; }
  else
    cool=$((cool + 30))
    [ $state = low ] && [ $cool -ge 600 ] && { curl -s -X POST -d "jobs=$HIGH" $URL >/dev/null; state=high; echo "$(date '+%F %T') cool -> jobs $HIGH"; }
  fi
  sleep 30
done
