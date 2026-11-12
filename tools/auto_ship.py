#!/usr/bin/env python3
"""Auto-ship for the arena governor: submits an arena strategy to CodinGame when that is worth it. One check per call.

GOOD ship: the arena leader beats the live strategy by z >= 2 (Elo gap / combined sigma, both rated in the current pool;
           if the live strategy is not in the pool, the leader must beat #2 by z >= 2).
LEARN ship: no GOOD ship, and a strategy whose params were never shipped is within z > -1 of the live one (not clearly
           worse) and in the arena's top 3: shipping it shows how a new idea does on the ladder. At most LEARN_PER_DAY.
Gates for every ship: >= MIN_GAMES rated games, 0 crashes, the live submission finished its ranking games (not in
progress) and was shipped >= MIN_GAP_MIN ago, smoke game in the ship flow passes. LEARN ships stop at LEARN_UNTIL,
GOOD ships at GOOD_UNTIL (contest end 2026-11-09 09:00 UTC; the last submission needs hours of ranking games).
Kill switch: the file arena/data/NO_AUTOSHIP. Log: arena/autoship.log. Uses the arena's ship flow (prepare + confirm),
which saves versions/submitted_<id>_<name>.cpp and the docs/RESULTS.md row. Never prints the token.
"""

import datetime, json, math, os, sys, time, urllib.parse, urllib.request

A = 'http://127.0.0.1:8787'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOG = os.path.join(ROOT, 'arena', 'autoship.log')
MIN_GAMES, MIN_GAP_MIN, LEARN_PER_DAY = 1500, 90, 4
LEARN_UNTIL = datetime.datetime(2026, 11, 8, 18, 0, tzinfo=datetime.timezone.utc)
GOOD_UNTIL = datetime.datetime(2026, 11, 9, 3, 0, tzinfo=datetime.timezone.utc)
DRY = '--dry' in sys.argv


def get(p):
    return json.load(urllib.request.urlopen(A + p, timeout=30))


def post(p, data, timeout=600):
    req = urllib.request.Request(A + p, data=urllib.parse.urlencode(data).encode(), method='POST')
    return json.load(urllib.request.urlopen(req, timeout=timeout))


def log(msg):
    line = f"{datetime.datetime.now().strftime('%F %T')} {msg}"
    print(line)
    with open(LOG, 'a') as f:
        f.write(line + '\n')


def z(a, b):
    return (a['elo'] - b['elo']) / max(1e-9, math.hypot(a['se'], b['se']))


def main():
    if os.path.exists(os.path.join(ROOT, 'arena', 'data', 'NO_AUTOSHIP')):
        return
    now = datetime.datetime.now(datetime.timezone.utc)
    if now > GOOD_UNTIL:
        return
    st, rt = get('/api/state'), get('/api/ratings')
    lad = st['ladder'].get('raw') or {}
    if not lad or lad.get('in_progress'):
        return  # current submission still ranking: let it finish
    ships = st.get('ships', [])
    last_t = max([int(s['t']) for s in ships] or [0])
    if time.time() - last_t < MIN_GAP_MIN * 60:
        return
    live_ship = next((s for s in ships if str(s['id']) == str(lad.get('submission_id'))), None)
    rows = [r for r in rt['rows'] if r['ok'] and not r['retired'] and r['g'] > 0]
    by = {r['name']: r for r in rows}
    cands = sorted(
        [
            r
            for r in rows
            if r['g'] >= MIN_GAMES
            and not r.get('crashes')
            and r['source'].endswith('.cpp')
            and not r['source'].startswith(('submitted_', 'versions/'))
        ],
        key=lambda r: -r['elo'],
    )
    if not cands:
        return
    live = by.get(live_ship['name']) if live_ship else None
    leader = cands[0]
    shipped_params = {(s['name']) for s in ships}
    pick, why = None, ''
    if live and leader['name'] != live['name'] and z(leader, live) >= 2:
        pick, why = (
            leader,
            f"GOOD: {leader['name']} {leader['elo']:.0f} beats live {live['name']} {live['elo']:.0f} (z {z(leader, live):.1f})",
        )
    elif not live and len(rows) > 1:
        second = sorted(rows, key=lambda r: -r['elo'])[1]
        if z(leader, second) >= 2:
            pick, why = (
                leader,
                f"GOOD: leader {leader['name']} beats #2 {second['name']} (z {z(leader, second):.1f}), live strategy not in the pool",
            )
    if not pick and live and now < LEARN_UNTIL:
        day = time.time() - 86400
        learn_today = (
            sum(
                1
                for l in open(LOG).read().splitlines()
                if ' SHIPPED LEARN' in l and time.mktime(time.strptime(l[:19], '%Y-%m-%d %H:%M:%S')) > day
            )
            if os.path.exists(LOG)
            else 0
        )
        if learn_today < LEARN_PER_DAY:
            for r in cands[:3]:
                if r['name'] not in shipped_params and r['name'] != live['name'] and z(r, live) > -1:
                    pick, why = (
                        r,
                        f"LEARN: {r['name']} {r['elo']:.0f} (never shipped, z {z(r, live):.1f} vs live {live['name']})",
                    )
                    break
    if not pick:
        return
    if DRY:
        log(f"DRY would ship {pick['name']}: {why}")
        return
    prep = post('/api/ship/prepare', {'name': pick['name']})
    if prep.get('error') or not prep.get('token') or prep.get('smoke', {}).get('crashed'):
        log(f"SKIP {pick['name']}: prepare failed: {prep.get('error') or prep.get('smoke')}")
        return
    res = post('/api/ship/confirm', {'token': prep['token']})
    if res.get('error'):
        log(f"FAILED {pick['name']}: {res['error']}")
        return
    kind = why.split(':')[0]
    log(
        f"SHIPPED {kind} {pick['name']} as {res.get('submission_id')} ({prep.get('bytes')} bytes, smoke max "
        f"{prep['smoke'].get('maxMs', 0):.1f} ms) - {why}"
    )


if __name__ == '__main__':
    try:
        main()
    except Exception as e:  # never break the governor
        log(f"ERROR {e}")
