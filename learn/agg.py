import json, sys, subprocess, glob, collections


def run(f):
    txt = subprocess.run(['python3', '-I', 'topjson.py', f], capture_output=True, text=True).stdout
    return subprocess.run(['./events'], input=txt, capture_output=True, text=True).stdout.splitlines()


grp = collections.defaultdict(lambda: collections.defaultdict(list))
for f in sorted(glob.glob('../topgames/games/*.json')):
    d = json.load(open(f))
    me = [p['me'] for p in d['players']].index(True)
    oprank = d['players'][1 - me]['rank'] or 999
    ev = run(f)
    for p in (0, 1):
        if p == me:
            g = 'us'
        else:
            g = 'top10' if oprank <= 10 else ('opp_win' if d['winner'] == p else 'opp_lose')
        S = [e.split() for e in ev if e.startswith('S ') and int(e.split()[2]) == p]
        A = [e.split() for e in ev if e.startswith('A ') and int(e.split()[2]) == p]
        K = [e.split() for e in ev if e.startswith('K ') and int(e.split()[2]) == 1 - p]  # kills by surround of opp
        U = {
            int(e.split()[1]): list(map(int, e.split()[3:]))
            for e in ev
            if e.startswith('U ') and int(e.split()[2]) == p
        }
        G = grp[g]
        G['n'].append(1)
        G['firstSpawn'].append(min([int(s[1]) for s in S] or [99]))
        for w, (a, b) in {'sp1_5': (1, 5), 'sp6_10': (6, 10), 'sp11_15': (11, 15)}.items():
            G[w].append(sum(1 for s in S if a <= int(s[1]) <= b) / (b - a + 1))
        last = {}
        for s in S:
            t, tri = int(s[1]), int(s[3])
            if tri in last:
                G['reuse'].append(t - last[tri])
            last[tri] = t
        G['spawnOnOwnUnit'] += [int(s[5]) > 0 for s in S]
        G['attacks'].append(len(A))
        G['atkKilled'] += [int(a[4]) for a in A]
        G['surroundKills'].append(sum(int(k[3]) for k in K))
        for t in (5, 10):
            if t in U:
                u = U[t]
                G['u%d' % t].append(u[0])
                G['tri%d' % t].append(u[1])
                G['house%d' % t].append(u[2])
                G['stack%d' % t].append(u[0] / max(1, u[3]))
avg = lambda l: sum(l) / max(1, len(l))
keys = [
    'n',
    'firstSpawn',
    'sp1_5',
    'sp6_10',
    'sp11_15',
    'reuse',
    'spawnOnOwnUnit',
    'attacks',
    'atkKilled',
    'surroundKills',
    'u5',
    'u10',
    'tri5',
    'tri10',
    'house5',
    'house10',
    'stack5',
    'stack10',
]
print('%-10s' % 'group' + ''.join('%9s' % k[:9] for k in keys))
for g, G in grp.items():
    print('%-10s' % g + ''.join('%9.2f' % (len(G[k]) if k == 'n' else avg(G[k])) for k in keys))
r = collections.Counter(min(x, 8) for x in grp['top10']['reuse'])
print('top10 reuse hist', sorted(r.items()))
r = collections.Counter(min(x, 8) for x in grp['us']['reuse'])
print('us reuse hist', sorted(r.items()))
