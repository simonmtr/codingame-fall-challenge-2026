#!/bin/sh
# topbatch.sh <seed> [top spec]: 40 games top v6 (LEAGUE=3, ITERS 100), traced; prints win summary and stats of
# both bots (learn/stat.sh) next to nothing else. Traces in /tmp/topbatch.
S=${1:-1}; T=${2:-top}
D=/tmp/topbatch; rm -rf $D; mkdir -p $D
cd "$(dirname "$0")/.."
LEAGUE=3 batch/batch --matchups <(echo "$T v6 40") --iters 100 --threads 4 --seed $S --quiet --trace $D/g --out $D/out.tsv 2>&1 | tail -2
: > $D/list
for i in $(seq 0 39); do
  seed=$((S + i / 2)); tp=$((i % 2))
  { echo "SEED $seed"; awk '{t=$1; p=substr($2,2); $1=""; $2=""; sub(/^  /,""); c[t,p]=$0; if(t>m)m=t} END{for(t=1;t<=m;t++) print c[t,0] "\t" c[t,1]}' $D/g.$i; } | LEAGUE=3 learn/replay > $D/r.$i
  echo "top $tp $D/r.$i" >> $D/list; echo "v6 $((1-tp)) $D/r.$i" >> $D/list
done
learn/stat.sh < $D/list
