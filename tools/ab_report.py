#!/usr/bin/env python3
"""Report a paired online A/B run made by tools/ab.sh.
Usage: tools/ab_report.py battles/ab40.tsv [nameA nameB]
Fetches missing test game logs into battles/, then prints per-opponent results, wins, the pairs where only one
version won, a two-sided sign test on those pairs, and any timeouts or invalid commands of our bot."""

import math, os, re, subprocess, sys

tsv = sys.argv[1]
names = sys.argv[2:4] if len(sys.argv) >= 4 else ['A', 'B']
root = os.path.dirname(os.path.abspath(tsv))
token = open(os.path.expanduser('~/.config/codingame/token')).read().strip()


def log(gid):
    path = os.path.join(root, f'ab_{gid}.log')
    if not os.path.exists(path) or os.path.getsize(path) == 0:
        out = subprocess.run(
            [
                'curl',
                '-s',
                '-H',
                f'Authorization: Bearer {token}',
                f'https://www.codingame.com/api/v1/test-games/{gid}?wait=30',
            ],
            capture_output=True,
        ).stdout
        open(path, 'wb').write(out)
    return open(path, errors='replace').read()


def result(gid):
    text = log(gid)
    agents = dict(re.findall(r'^\s+(\d) (\S+) .*agent_id', text, re.M))
    me = next(i for i, n in agents.items() if n == 'simonmtr')
    opp = '1' if me == '0' else '0'
    scores = dict(re.findall(r'(\d)=(-?\d+)', re.search(r'scores: (.*)', text).group(1)))
    s_me, s_opp = int(scores[me]), int(scores[opp])
    res = 'W' if s_me > s_opp else 'D' if s_me == s_opp else 'L'
    problems = re.findall(r'\$' + me + r'[^\n]*(?:timeout|not provided|Unknown command|invalid)', text, re.I)
    return res, s_me, s_opp, problems


wins = [0, 0]
only = [0, 0]
rows = 0
for line in open(tsv):
    parts = line.split()
    if len(parts) < 4:
        print('incomplete:', line.strip())
        continue
    nick, seed, a, b = parts
    ra, rb = result(a), result(b)
    rows += 1
    for k, r in enumerate((ra, rb)):
        wins[k] += r[0] == 'W'
    if ra[0] == 'W' and rb[0] != 'W':
        only[0] += 1
    if rb[0] == 'W' and ra[0] != 'W':
        only[1] += 1
    flag = ' '.join(f'{names[k]} PROBLEM: {r[3][0][:60]}' for k, r in enumerate((ra, rb)) if r[3])
    print(f'{nick:<16} {names[0]}: {ra[0]} {ra[1]:>5}-{ra[2]:<5} {names[1]}: {rb[0]} {rb[1]:>5}-{rb[2]:<5} {flag}')

n = only[0] + only[1]
k = min(only)
p = min(1.0, 2 * sum(math.comb(n, i) for i in range(k + 1)) / 2**n) if n else 1.0
print(f'\n{rows} opponents: {names[0]} won {wins[0]}, {names[1]} won {wins[1]}')
print(f'only {names[0]} won: {only[0]}, only {names[1]} won: {only[1]}, sign test p = {p:.3f}')
