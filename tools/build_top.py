#!/usr/bin/env python3
"""Compile our best ladder submissions into a local opponent pool.
Usage: tools/build_top.py [count]   (default 3)
Reads the Submissions table of docs/RESULTS.md, takes the submissions with the best final league rank (rows still ranking
or replaced before 100% are skipped), compiles their saved code into sim/top1, sim/top2, ... and prints the
sim opponent argument, e.g. pool:./top1,./top2,./top3 (run from sim/)."""

import os, re, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
count = int(sys.argv[1]) if len(sys.argv) > 1 else 3
rows = []
for line in open(os.path.join(root, 'docs', 'RESULTS.md')):
    cells = [c.strip() for c in line.strip().strip('|').split('|')]
    if len(cells) < 5 or not cells[0].isdigit():
        continue
    code = re.search(r'`([^`]+\.cpp)`', cells[3])
    rank = re.fullmatch(r'Silver (\d+)/\d+', cells[4])
    if code and rank:
        rows.append((int(rank.group(1)), cells[0], code.group(1), cells[2].split(':')[0]))
rows.sort()
names = []
for k, (rank, sid, code, bot) in enumerate(rows[:count], 1):
    out = os.path.join(root, 'sim', f'top{k}')
    subprocess.run(['g++', '-O2', '-std=c++17', '-o', out, os.path.join(root, code)], check=True)
    print(f'top{k}: {bot} (submission {sid}, Silver rank {rank}) from {code}', file=sys.stderr)
    names.append(f'./top{k}')
print('pool:' + ','.join(names))
