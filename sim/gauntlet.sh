#!/bin/bash
# Usage: gauntlet.sh "<bot command>" [games] [seed]  -> win rate vs each opponent in OPPONENTS
# Win rate counts draws as half; +- is the 95% interval. Games run in parallel (SIM_JOBS, default 4).
cd "$(dirname "$0")"
BOT="$1"; GAMES=${2:-200}; SEED=${3:-20000}
# default: our 3 best ladder submissions (tools/build_top.py) plain and with jittered weights, one picked per map
OPPONENTS=${OPPONENTS:-"pool:./top1,./top2,./top3,jitter:./top1,jitter:./top2,jitter:./top3"}
line="$BOT:"
for o in $OPPONENTS; do
  r=$(./sim "$BOT" "$o" "$GAMES" "$SEED" | tail -1)
  w=$(echo "$r" | sed -E 's/A wins ([0-9]+), losses ([0-9]+), draws ([0-9]+).*/\1 \2 \3/')
  read W L D <<< "$w"
  line="$line $(python3 -c "w,l,d=$W,$L,$D;n=w+l+d;p=(w+d/2)/n;o=\"$o\";name='pool' if o.startswith('pool:') else o.split('/')[-1];print(f'vs {name} {100*p:.0f}%±{196*(p*(1-p)/n)**.5:.0f}', end='')")"
done
echo "$line"
