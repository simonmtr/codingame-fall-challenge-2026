#!/usr/bin/env python3
"""losses.py <after_game_id> [player agent_id, e.g. 6851579]: classify our live losses (source battle, our agent) after a game id.
Note: game logs miss stdout on some turns ("" for a player, also for winners), so the replay is only trusted up to the
first turn with an empty output of either player (`ok`); every loser has score -1, so -1 is no timeout signal.
Causes: gap (log gap before t10), outgrown (fewer units at t10), surrounded (>= 5 of our units
killed by surrounds before the end), dominated (opponent holds >= 80% of triangles at the end), other.
Prints one line per loss and counts. Run with python3 -I from the repo root."""

import csv, json, os, subprocess, sys

after, agent = sys.argv[1], (int(sys.argv[2]) if len(sys.argv) > 2 else None)
env = dict(os.environ, LEAGUE='3')
rows = list(csv.reader(open('topgames/index.tsv'), delimiter='\t'))[1:]
ids = [r for r in rows[[r[0] for r in rows].index(after) + 1 :]] if after != '0' else rows
cnt, wins = {}, 0
for r in ids:
    if r[1] != 'battle':
        continue
    g = json.load(open('topgames/games/%s.json' % r[0]))
    me = [p for p in g['players'] if p['me']][0]
    if agent and me['agent_id'] != agent:
        continue
    m = me['index']
    if r[10] == str(m):
        wins += 1
        continue
    txt = subprocess.run(
        ['python3', '-I', 'learn/topjson.py', 'topgames/games/%s.json' % r[0]], capture_output=True, text=True
    ).stdout
    rep = subprocess.run(['learn/replay'], input=txt, capture_output=True, text=True, env=env).stdout.splitlines()
    ev = subprocess.run(['learn/events'], input=txt, capture_output=True, text=True, env=env).stdout.splitlines()
    ntri = int(rep[0].split('tris=')[1])
    st = {}
    for l in rep[2:]:
        a = l.split('|')
        if len(a) < 4 or not a[0].strip().isdigit():
            continue
        st[int(a[0])] = [a[1 + p].split() for p in (0, 1)]
    last = max(st)
    u = lambda t, p: int(st[min(t, last)][p][0])
    kills = sum(int(l.split()[3]) for l in ev if l.startswith('K ') and int(l.split()[2]) == m)
    o = 1 - m
    empty = [i + 1 for i, x in enumerate(g['turns']) if '' in x]
    ok = empty[0] - 1 if empty else last
    kills = sum(
        int(l.split()[3]) for l in ev if l.startswith('K ') and int(l.split()[2]) == m and int(l.split()[1]) <= ok
    )
    if ok < 10:
        c = 'gap'
    elif u(10, m) < u(10, o):
        c = 'outgrown'
    elif kills >= 5:
        c = 'surrounded'
    elif int(st[ok][o][1]) >= 0.8 * ntri:
        c = 'dominated'
    else:
        c = 'other'
    cnt[c.split('@')[0]] = cnt.get(c.split('@')[0], 0) + 1
    opp = g['players'][o]
    print(
        r[0],
        c,
        '%s(%s)' % (opp['nickname'], opp['rank']),
        'u5 %d-%d u10 %d-%d u15 %d-%d kills %d ok %d last %d'
        % (u(5, m), u(5, o), u(10, m), u(10, o), u(15, m), u(15, o), kills, ok, last),
    )
print('wins', wins, 'losses', sum(cnt.values()), cnt)
