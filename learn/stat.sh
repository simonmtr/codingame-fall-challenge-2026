#!/bin/sh
# stat.sh: reads lines "<label> <player 0|1> <replay output file>", prints group means:
# units t5/t10/t15, houses t10, spawns per turn t6-13, stack (units per occupied house) t10
awk '
FNR==1 && FILENAME!="-" {}
{ lab=$1; p=$2; f=$3; n[lab]++
  while ((getline l < f) > 0) { split(l, a, "|"); t=a[1]+0; if (t<1) continue; split(a[2+p], x, " ")
    if (t==5) u5[lab]+=x[1]; if (t==10) {u10[lab]+=x[1]; h10[lab]+=x[3]; split(x[7], s, "/"); st[lab]+=s[1]}
    if (t==15) u15[lab]+=x[1]; if (t>=6 && t<=13) sp[lab]+=x[4]/8 }
  close(f) }
END { printf "%-8s %3s %5s %5s %5s %5s %6s %5s\n","group","n","u5","u10","u15","h10","sp6-13","stk10"
  for (l in n) printf "%-8s %3d %5.1f %5.1f %5.1f %5.1f %6.2f %5.2f\n", l, n[l], u5[l]/n[l], u10[l]/n[l], u15[l]/n[l], h10[l]/n[l], sp[l]/n[l], st[l]/n[l] }'
