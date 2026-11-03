#!/bin/bash
# Online paired A/B: tools/ab.sh <codeA.cpp> <codeB.cpp> <opponents file: "rank agent_id nick" lines> <out tsv>
# Plays A and B against each opponent on the same random seed; appends "nick seed idA idB" to the out file.
# GAP=<seconds> between test games (default 7; use 31 for long runs: 30 test games per 15 minutes).
GAP=${GAP:-7}
cd "$(dirname "$0")/.."
T="Authorization: Bearer $(cat ~/.config/codingame/token)"; API=https://www.codingame.com/api/v1
run() { # code agent seed -> test_game_id (retries on rate limit)
  for try in 1 2 3 4; do
    r=$(jq -n --rawfile code "$1" --argjson a "$2" --arg s "seed=$3" '{language: "C++", code: $code, opponents: [$a], game_options: $s}' \
      | curl -s -H "$T" -X POST "$API/challenges/fall-challenge-2026/test-games?wait=30" -H 'Content-Type: application/json' --data-binary @-)
    id=$(echo "$r" | grep -oE '"test_game_id":[0-9]+' | head -1 | cut -d: -f2)
    if [ -n "$id" ]; then echo "$id"; return; fi
    sleep 60
  done
}
while read rank aid nick; do
  seed=$((RANDOM * 1000 + rank))
  a=$(run "$1" $aid $seed); sleep $GAP
  b=$(run "$2" $aid $seed); sleep $GAP
  echo "$nick $seed $a $b" >> "$4"
done < "$3"
