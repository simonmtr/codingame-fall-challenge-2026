import json, sys, subprocess, glob

for f in sorted(glob.glob('../topgames/games/*.json')):
    d = json.load(open(f))
    me = [p['me'] for p in d['players']].index(True)
    op = 1 - me
    txt = subprocess.run(['python3', '-I', 'topjson.py', f], capture_output=True, text=True).stdout
    out = subprocess.run(['./replay'], input=txt, capture_output=True, text=True).stdout.splitlines()[2:]
    rows = []
    for l in out:
        parts = l.split('|')
        t = int(parts[0])
        a = parts[1].split()
        b = parts[2].split()
        rows.append((t, a, b))
    last = rows[-1]

    def s(r, p):
        x = r[1 + p]
        return '%2su %2st %2sh' % (x[0], x[1], x[2])

    pick = [r for r in rows if r[0] in (5, 10, 20)] + [last]
    print(
        '%-14s r%-4s %-4s W=%s T=%3d sc=%s |'
        % (
            d['players'][op]['nickname'][:14],
            d['players'][op]['rank'],
            d['source'][:4],
            'us' if d['winner'] == me else 'op',
            len(d['turns']),
            d['scores'][me] if True else 0,
        ),
        ' '.join('t%d us[%s] op[%s]' % (r[0], s(r, me), s(r, op)) for r in pick),
    )
