# agg2.py label0 label1 files...: event stats per player of traced local games (txt in topjson format)
import sys, subprocess, collections

l0, l1, files = sys.argv[1], sys.argv[2], sys.argv[3:]
grp = collections.defaultdict(lambda: collections.defaultdict(list))
for f in files:
    ev = subprocess.run(['./events'], stdin=open(f), capture_output=True, text=True).stdout.splitlines()
    for p, g in ((0, l0), (1, l1)):
        S = [e.split() for e in ev if e.startswith('S ') and int(e.split()[2]) == p]
        A = [e.split() for e in ev if e.startswith('A ') and int(e.split()[2]) == p]
        K = [e.split() for e in ev if e.startswith('K ') and int(e.split()[2]) == 1 - p]
        U = {
            int(e.split()[1]): list(map(int, e.split()[3:]))
            for e in ev
            if e.startswith('U ') and int(e.split()[2]) == p
        }
        G = grp[g]
        G['n'].append(1)
        G['firstSpawn'].append(min([int(s[1]) for s in S] or [99]))
        for w, (a, b) in {'sp1_5': (1, 5), 'sp6_10': (6, 10), 'sp11_15': (11, 15), 'sp16_25': (16, 25)}.items():
            G[w].append(sum(1 for s in S if a <= int(s[1]) <= b) / (b - a + 1))
        last = {}
        for s in S:
            t, tri = int(s[1]), int(s[3])
            if tri in last:
                G['reuse'].append(t - last[tri])
            last[tri] = t
        G['attacks'].append(len(A))
        G['surrKills'].append(sum(int(k[3]) for k in K))
        for t in (5, 10, 20):
            if t in U:
                u = U[t]
                G['u%d' % t].append(u[0])
                G['tri%d' % t].append(u[1])
                G['house%d' % t].append(u[2])
avg = lambda l: sum(l) / max(1, len(l))
keys = [
    'n',
    'firstSpawn',
    'sp1_5',
    'sp6_10',
    'sp11_15',
    'sp16_25',
    'reuse',
    'attacks',
    'surrKills',
    'u5',
    'u10',
    'u20',
    'tri5',
    'tri10',
    'house10',
]
print('%-10s' % 'group' + ''.join('%9s' % k[:9] for k in keys))
for g, G in grp.items():
    print('%-10s' % g + ''.join('%9.2f' % (len(G[k]) if k == 'n' else avg(G[k])) for k in keys))
