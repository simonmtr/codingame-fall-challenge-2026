#!/usr/bin/env python3
"""Greedy search over a bot's S_* strategy flags with the batch engine.

Start from a configuration (default: v3 with the 15 new flags off = arena's v3-base). Each round toggles every flag
once (on->off or off->on), plays each toggled config against the current one (paired maps, both seats), and keeps the
best toggle if its win rate reaches --min-win. Stops when no toggle reaches it. Each round's winner is registered in
the arena (http://127.0.0.1:8787) as <prefix>-r<round>, so it gets rated there too.

Usage: tools/flag_search.py [--bot v3] [--games 200] [--iters 50] [--threads 6] [--min-win 0.56] [--rounds 8]
Log: learn/flag_search.log, one JSON line per round in learn/journal.jsonl."""

import argparse, datetime, json, os, re, subprocess, sys, urllib.parse, urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NEW = 'THIN SPREAD SPAWN_FRONT RUSH HOLD ENDGAME DOMINATE CONTEST STEAL SNIPE GUARD_ATTACK SAFE BLOCK PATH_ADD PATH_CUT'.split()


PAUSE_FILE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'arena/data/PAUSED')


def wait_if_paused():
    """The arena dashboard's Pause button creates arena/data/PAUSED; wait while it exists."""
    import time as _t

    while os.path.exists(PAUSE_FILE):
        _t.sleep(5)


def log(msg):
    line = f'{datetime.datetime.now():%H:%M:%S} {msg}'
    print(line, flush=True)
    with open(os.path.join(ROOT, 'learn/flag_search.log'), 'a') as f:
        f.write(line + '\n')


def journal(**kw):
    kw = {'t': datetime.datetime.utcnow().strftime('%Y-%m-%dT%H:%M:%SZ'), **kw}
    with open(os.path.join(ROOT, 'learn/journal.jsonl'), 'a') as f:
        f.write(json.dumps(kw) + '\n')


def spec(bot, cfg):
    return bot + ':' + ','.join(f'{k}={v}' for k, v in sorted(cfg.items()))


def flags_of(bot):
    out = subprocess.run([os.path.join(ROOT, 'batch/batch'), '--list'], capture_output=True, text=True).stdout
    lines = out.split('\n')
    i = lines.index(bot)
    return {k: int(float(v)) for k, v in (kv.split('=') for kv in lines[i + 1].split()) if k.startswith('S_')}


def run_round(bot, cur, cands, a, rnd):
    mfile = os.path.join(ROOT, f'learn/flag_search_r{rnd}.matchups')
    with open(mfile, 'w') as f:
        for name, cfg in cands:
            f.write(f'{spec(bot, cfg)} {spec(bot, cur)} {a.games}\n')
    out = subprocess.run(
        [
            os.path.join(ROOT, 'batch/batch'),
            '--matchups',
            mfile,
            '--iters',
            str(a.iters),
            '--threads',
            str(a.threads),
            '--seed',
            str(1000 * rnd + 1),
            '--quiet',
            '--out',
            os.path.join(ROOT, f'batch/out/flag_search_r{rnd}.tsv'),
        ],
        capture_output=True,
        text=True,
        cwd=ROOT,
    )
    res = {}
    for line in out.stdout.split('\n'):
        m = re.match(r'(\S+) vs (\S+): (\d+) games, A wins (\d+), draws (\d+), losses (\d+)', line)
        if m:
            n, w, d = int(m[3]), int(m[4]), int(m[5])
            res[m[1]] = (w + d / 2) / n
    return [(name, cfg, res.get(spec(bot, cfg), 0.0)) for name, cfg in cands]


def register(name, bot, cur, note):
    params = ' '.join(f'{k}={v}' for k, v in sorted(cur.items()))
    data = urllib.parse.urlencode(
        {'action': 'add', 'name': name, 'source': f'bots/{bot}.cpp', 'params': params, 'note': note}
    ).encode()
    try:
        print(urllib.request.urlopen('http://127.0.0.1:8787/api/strategy', data, timeout=10).read().decode())
    except Exception as e:
        log(f'arena registration failed: {e}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--bot', default='v3')
    ap.add_argument('--games', type=int, default=200)
    ap.add_argument('--iters', type=int, default=50)
    ap.add_argument('--threads', type=int, default=6)
    ap.add_argument('--min-win', type=float, default=0.56)
    ap.add_argument('--rounds', type=int, default=8)
    ap.add_argument('--prefix', default='v3-fs')
    a = ap.parse_args()
    os.makedirs(os.path.join(ROOT, 'learn'), exist_ok=True)
    defaults = flags_of(a.bot)
    cur = {f'S_{k}': 0 for k in NEW if f'S_{k}' in defaults}  # start = v3-base (overrides of the defaults)
    log(f'start {spec(a.bot, cur)}; {len(defaults)} flags, {a.games} games per toggle, iters {a.iters}')
    for rnd in range(1, a.rounds + 1):
        cands = []
        for f in sorted(defaults):
            eff = cur.get(f, defaults[f])
            cfg = dict(cur)
            cfg[f] = 1 - eff
            if cfg[f] == defaults[f]:
                del cfg[f]
            cands.append((f'{f}={1 - eff}', cfg))
        wait_if_paused()
        res = sorted(run_round(a.bot, cur, cands, a, rnd), key=lambda x: -x[2])
        log(f'round {rnd}: ' + ', '.join(f'{n} {w:.0%}' for n, _, w in res[:6]) + ' ...')
        name, cfg, w = res[0]
        if w < a.min_win:
            log(f'round {rnd}: no toggle reaches {a.min_win:.0%} (best {name} {w:.0%}); final {spec(a.bot, cur)}')
            journal(
                kind='experiment',
                title=f'flag search finished after {rnd - 1} changes',
                detail=spec(a.bot, cur),
                result=f'best remaining toggle {name} {w:.0%}',
                strategies=[f'{a.prefix}-r{rnd - 1}'] if rnd > 1 else [],
            )
            return
        cur = cfg
        sname = f'{a.prefix}-r{rnd}'
        log(f'round {rnd}: keep {name} ({w:.0%} vs previous) -> {sname}')
        journal(
            kind='experiment',
            title=f'flag search round {rnd}: {name}',
            detail=spec(a.bot, cur),
            result=f'{w:.0%} of {a.games} games vs round {rnd - 1}',
            strategies=[sname],
        )
        register(sname, a.bot, cur, f'flag search round {rnd}: {name}, {w:.0%} vs previous')
    log(f'stopped after {a.rounds} rounds; final {spec(a.bot, cur)}')


if __name__ == '__main__':
    main()
