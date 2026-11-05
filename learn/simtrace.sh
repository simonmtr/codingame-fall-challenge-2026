#!/bin/sh
# simtrace.sh botA botB seed outprefix: one game (A = p0) traced, writes <out>.txt in topjson format
A=$1; B=$2; S=$3; O=$4
rm -f $O.0 $O.1
TRACE=$O SPEEDUP=7 SIM_JOBS=1 ../sim/sim $A $B 1 $S 2>/dev/null | tail -1
{ echo "SEED $S"; paste $O.0 $O.1; } > $O.txt
