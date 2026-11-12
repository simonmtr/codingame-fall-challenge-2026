#!/usr/bin/env python3
"""Where are triangles and units over the game? Replays ladder battles exactly (both seats from the log) and averages,
for won and lost games, the triangles and units each side holds on its own half and on the opponent's half.
Usage: tools/side_stats.py <battle list json> [turns...]"""

import json, os, re, subprocess, sys, tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
lst = sys.argv[1]
turns = [int(t) for t in sys.argv[2:]] or [15, 30, 60, 90, 120]
battles = json.load(open(lst))['battles']
agg = {True: {t: [] for t in turns}, False: {t: [] for t in turns}}
for b in battles:
    if not b['done']:
        continue
    log = os.path.join(os.path.dirname(lst), f"g{b['game_id']}.log")
    text = open(log, errors='replace').read()
    agents = dict(re.findall(r'^\s+(\d) (\S+) .*agent_id', text, re.M))
    me = int(next(i for i, n in agents.items() if n == 'simonmtr'))
    d = tempfile.mkdtemp()
    subprocess.run([os.path.join(root, 'tools/replay_extract.py'), log, d], capture_output=True, check=True)
    env = dict(os.environ, MAPFILE=f'{d}/map.txt', SIDESTATS='1', SIM_JOBS='1')
    seat = lambda p: f'env REPLAY_CMDS={d}/cmds{p}.txt {root}/sim/replay_bot'
    err = subprocess.run(
        [os.path.join(root, 'sim/sim'), seat(0), seat(1), '1'], env=env, capture_output=True, text=True
    ).stderr
    rows = {}
    for line in err.splitlines():
        if line.startswith('side '):
            v = list(map(int, line.split()[1:]))
            rows[v[0]] = v[1:]
    # player 0 starts on the left half (half 0). Re-index to (mine, theirs) from my seat.
    for t in turns:
        if t not in rows:
            continue
        tr00, tr01, tr10, tr11, un00, un01, un10, un11 = rows[t]
        if me == 0:
            r = (tr00, tr01, tr10, tr11, un00, un01, un10, un11)
        else:  # my half is half 1
            r = (tr11, tr10, tr01, tr00, un11, un10, un01, un00)
        agg[b['my_position'] == 0][t].append(r)
labels = [
    'my tris on my half',
    'my tris on their half',
    'their tris on my half',
    'their tris on their half',
    'my units on my half',
    'my units on their half',
    'their units on my half',
    'their units on their half',
]
for won in (True, False):
    print(('WON' if won else 'LOST') + ' games:')
    print('  turn ' + ' | '.join(f'{l}' for l in labels))
    for t in turns:
        rs = agg[won][t]
        if rs:
            print(
                f'  {t:>4} ({len(rs):>2}) ' + ' | '.join(f'{sum(r[i] for r in rs) / len(rs):>5.1f}' for i in range(8))
            )
