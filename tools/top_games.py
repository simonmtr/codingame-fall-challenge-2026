#!/usr/bin/env python3
"""Collect games of the best TryAngle Catch players (fall-challenge-2026) into topgames/.

Usage:
  tools/top_games.py --once [--top 50] [--test-per-poll 4]
  tools/top_games.py --loop 600 [--top 50] [--test-per-poll 4]

One poll: leaderboard top N -> topgames/top.tsv and leaderboard.jsonl; our battles (current and previous
submissions) where an opponent is in the top N or ranked above us -> topgames/games/<game_id>.json; then up to
--test-per-poll test games of our current submitted code against the strongest opponents from /opponents that
have no saved test game in the last 24 h. Saved games are never fetched again. Appends topgames/index.tsv and
topgames/poll.log. Never submits code. Format: docs/top-games-format.md. Standard library only.
"""

import argparse
import datetime
import glob
import json
import os
import re
import time
import urllib.error
import urllib.parse
import urllib.request

BASE = 'https://www.codingame.com/api/v1'
CHALLENGE = 'fall-challenge-2026'
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'topgames')
GAMES = os.path.join(OUT, 'games')
TOKEN_FILE = os.path.expanduser('~/.config/codingame/token')
MAX_RETRIES_429 = 3
MAX_SLEEP = 120
TEST_POLLS = 8  # GET rounds of wait=30 per test game (about 4 minutes)
MIN_INTERVAL = 1.2  # seconds between requests: at most 50 per minute, under half the limit
INDEX_HEADER = 'game_id\tsource\tfetched_at\tleague\tp0\trank0\tp1\trank1\tscore0\tscore1\twinner\tturns\n'


def now_iso():
    return datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


def cell(x):
    if x is None:
        return '-'
    return str(x).replace('\t', ' ').replace('\n', ' ')


def write_atomic(path, text):
    tmp = path + '.tmp'
    with open(tmp, 'w') as f:
        f.write(text)
    os.replace(tmp, path)


def append(path, text):
    with open(path, 'a') as f:
        f.write(text)


def log_line(msg):
    os.makedirs(OUT, exist_ok=True)
    append(os.path.join(OUT, 'poll.log'), f'{now_iso()} {msg}\n')


def num(x):
    if isinstance(x, float) and x.is_integer():
        return int(x)
    return x


def parse_body(text):
    try:
        return json.loads(text)
    except ValueError:
        return text


class ApiError(Exception):
    def __init__(self, status, slug=None, code=None, detail=None):
        super().__init__(f'HTTP {status} {slug or ""} {code or ""} {detail or ""}'.strip())
        self.status, self.slug, self.code, self.detail = status, slug, code, detail


class Api:
    """Thin urllib client: counts requests, reads RateLimit headers, backs off on 429."""

    def __init__(self):
        with open(TOKEN_FILE) as f:
            self.token = f.read().strip()
        self.requests = 0
        self.remaining = None  # requests_1m remaining, from the last response
        self.reset_in = 0
        self.last = 0.0

    def _note(self, headers):
        m = re.search(r'"requests_1m";r=(\d+);t=(\d+)', headers.get('RateLimit', '') or '')
        if m:
            self.remaining, self.reset_in = int(m.group(1)), int(m.group(2))

    def request(self, method, path, body=None, query=None):
        url = BASE + path
        if query:
            url += '?' + urllib.parse.urlencode(query)
        if self.remaining is not None and self.remaining <= 5:
            time.sleep(min(self.reset_in + 1, MAX_SLEEP))
        time.sleep(max(0.0, MIN_INTERVAL - (time.time() - self.last)))
        data = json.dumps(body).encode() if body is not None else None
        for attempt in range(MAX_RETRIES_429 + 1):
            req = urllib.request.Request(
                url,
                data=data,
                method=method,
                headers={
                    'Authorization': 'Bearer ' + self.token,
                    'Accept': 'application/json',
                    'Content-Type': 'application/json',
                },
            )
            self.requests += 1
            self.last = time.time()
            try:
                with urllib.request.urlopen(req, timeout=60) as r:
                    self._note(r.headers)
                    return r.status, parse_body(r.read().decode('utf-8', 'replace'))
            except urllib.error.HTTPError as e:
                self._note(e.headers)
                text = e.read().decode('utf-8', 'replace')
                if e.code == 429 and attempt < MAX_RETRIES_429:
                    retry = e.headers.get('Retry-After') or ''
                    time.sleep(min(int(retry) if retry.isdigit() else 30, MAX_SLEEP) + 1)
                    continue
                prob = parse_body(text)
                prob = prob if isinstance(prob, dict) else {}
                slug = (prob.get('type') or '').rstrip('/').rsplit('/', 1)[-1] or None
                raise ApiError(e.code, slug, prob.get('code'), prob.get('detail') or prob.get('title'))
            except urllib.error.URLError as e:
                raise ApiError(0, None, None, f'network error: {e.reason}')


def leaderboard(api, top):
    """Top rows, extended down to our own rank so opponents ranked above us are known. Returns (rows, me)."""
    rows, me, want = [], None, top
    while len(rows) < want and len(rows) < 1000:
        limit = min(100, want - len(rows))
        _, data = api.request(
            'GET', f'/challenges/{CHALLENGE}/leaderboard', query={'offset': len(rows), 'limit': limit}
        )
        page = data.get('rows', [])
        me = data.get('me') or me
        rows += page
        if me and me.get('rank'):
            want = max(top, min(me['rank'], 1000))
        if len(page) < limit:
            break
    return rows, me


def save_leaderboard(rows, top, fetched):
    head = 'rank\tnickname\tleague\tscore\tlanguage\tagent_id\tfetched_at\n'
    body = ''.join(
        '\t'.join(
            cell(x)
            for x in [
                r.get('rank'),
                r.get('nickname'),
                r.get('league'),
                r.get('score'),
                r.get('language'),
                r.get('agent_id'),
                fetched,
            ]
        )
        + '\n'
        for r in rows[:top]
    )
    write_atomic(os.path.join(OUT, 'top.tsv'), head + body)
    snap = {
        't': fetched,
        'rows': [
            {
                'rank': r.get('rank'),
                'nickname': r.get('nickname'),
                'league': r.get('league'),
                'score': r.get('score'),
                'agent_id': r.get('agent_id'),
            }
            for r in rows[:top]
        ],
    }
    append(os.path.join(OUT, 'leaderboard.jsonl'), json.dumps(snap, separators=(',', ':')) + '\n')


def battles_of(api, submission_id, pages):
    out, before = [], None
    for _ in range(pages):
        query = {'submission': submission_id, 'limit': 100}
        if before:
            query['before'] = before
        _, data = api.request('GET', f'/challenges/{CHALLENGE}/battles', query=query)
        out += data.get('battles', [])
        before = data.get('next_before')
        if not before:
            break
    return out


def is_turn_frame(f):
    """A frame where the agent acted: printed, errored, wrote stderr, or timed out. Summary-only frames are not turns."""
    if 'stdout' in f or 'error' in f or 'stderr' in f or set(f) <= {'frame', 'agent'}:
        return True
    text = ' '.join(str(f.get(k, '')) for k in ('referee', 'summary')).lower()
    return 'timeout' in text or 'not provided' in text


def turns_of(log, n):
    per = [[] for _ in range(n)]
    for f in log.get('frames', []):
        a = f.get('agent')
        if isinstance(a, int) and 0 <= a < n and is_turn_frame(f):
            per[a].append(f.get('stdout', ''))
    count = max((len(p) for p in per), default=0)
    return [[p[i] if i < len(p) else '' for p in per] for i in range(count)]


def build_game(game_id, source, log, league, rank_of, my_rank, fetched):
    agents = log.get('agents', [])
    players = []
    for a in agents:
        aid, me = a.get('agent_id'), bool(a.get('me'))
        rank = my_rank if me and my_rank is not None else rank_of.get(aid, a.get('rank'))
        players.append({'index': a.get('index'), 'nickname': a.get('name'), 'agent_id': aid, 'rank': rank, 'me': me})
    scores = [num(x) for x in log.get('scores') or []] or None
    ranking = log.get('ranking') or []
    if scores and len(scores) >= 2 and scores[0] == scores[1]:
        winner = None
    else:
        winner = ranking[0] if ranking else None
    opts = log.get('game_options') or ''
    map_ = {k: None for k in ('nodes', 'edges', 'units')}
    for k, v in re.findall(r'^(nodes|edges|units)=(\S*)', opts, re.M):
        map_[k] = v
    return {
        'game_id': game_id,
        'source': source,
        'fetched_at': fetched,
        'league': league,
        'players': players,
        'scores': scores,
        'winner': winner,
        'map': map_,
        'turns': turns_of(log, len(agents)),
    }


def saved_ids():
    return {int(os.path.basename(p)[:-5]) for p in glob.glob(os.path.join(GAMES, '*.json'))}


def save_game(game):
    path = os.path.join(GAMES, f"{game['game_id']}.json")
    if os.path.exists(path):
        return False
    write_atomic(path, json.dumps(game, separators=(',', ':')) + '\n')
    p = game['players']
    s = game['scores'] or [None, None]
    if not os.path.exists(os.path.join(OUT, 'index.tsv')):
        append(os.path.join(OUT, 'index.tsv'), INDEX_HEADER)
    append(
        os.path.join(OUT, 'index.tsv'),
        '\t'.join(
            cell(x)
            for x in [
                game['game_id'],
                game['source'],
                game['fetched_at'],
                game['league'],
                p[0]['nickname'],
                p[0]['rank'],
                p[1]['nickname'],
                p[1]['rank'],
                s[0],
                s[1],
                game['winner'],
                len(game['turns']),
            ]
        )
        + '\n',
    )
    return True


def recent_test_agents():
    """agent_ids of opponents in test games saved in the last 24 h (file mtime is the save time)."""
    cutoff = time.time() - 24 * 3600
    seen = set()
    for path in glob.glob(os.path.join(GAMES, '*.json')):
        if os.path.getmtime(path) < cutoff:
            continue
        with open(path) as f:
            game = json.load(f)
        if game.get('source') == 'test':
            seen.update(p['agent_id'] for p in game['players'] if not p['me'])
    return seen


def run_test(api, code, language, opponent_id):
    """Start one test game against opponent_id and wait for it. Returns (log, None) or (None, reason)."""
    body = {'language': language, 'code': code, 'opponents': [opponent_id], 'show_in_ide': False}
    _, data = api.request(
        'POST', f'/challenges/{CHALLENGE}/test-games', body=body, query={'wait': 30, 'format': 'json'}
    )
    tid = data.get('test_game_id')
    rounds = 0
    while data.get('status') == 'running' and rounds < TEST_POLLS:
        rounds += 1
        _, data = api.request('GET', f'/test-games/{tid}', query={'wait': 30, 'format': 'json'})
    if data.get('status') != 'done':
        return None, data.get('failure') or data.get('status') or 'no status'
    log = data.get('log') or {}
    if isinstance(log, dict):
        log.setdefault('game_id', tid)
    return log, None


PAUSE_FILE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'arena/data/PAUSED')


def wait_if_paused():
    """The arena dashboard's Pause button creates arena/data/PAUSED; wait while it exists."""
    import time as _t

    while os.path.exists(PAUSE_FILE):
        _t.sleep(5)


def poll(args):
    wait_if_paused()
    started = time.time()
    api = Api()
    os.makedirs(GAMES, exist_ok=True)
    fetched = now_iso()
    stats = {'battle': 0, 'test': 0}
    errors = []
    rows, me = [], None
    try:
        rows, me = leaderboard(api, args.top)
        save_leaderboard(rows, args.top, fetched)
    except ApiError as e:
        errors.append(f'leaderboard: {e}')

    my_rank = me.get('rank') if me else None
    my_agent = me.get('agent_id') if me else None
    league = me.get('league') if me else None
    rank_of = {r['agent_id']: r.get('rank') for r in rows if r.get('agent_id') is not None}

    def relevant(agent_id):
        r = rank_of.get(agent_id)
        return r is not None and (r <= args.top or (my_rank is not None and r < my_rank))

    saved = saved_ids()
    cur = None
    try:
        _, subs = api.request('GET', f'/challenges/{CHALLENGE}/submissions')
        sub_list = subs.get('submissions', [])
        cur = next((s for s in sub_list if s.get('current')), sub_list[0] if sub_list else None)
        chosen = [cur] + [s for s in sub_list if s is not cur][: max(0, args.submissions - 1)] if cur else []
    except ApiError as e:
        errors.append(f'submissions: {e}')
        chosen = []

    # Ranking games of our current and previous submissions
    candidates = []
    for s in chosen:
        try:
            for b in battles_of(api, s['submission_id'], args.battle_pages):
                if not b.get('done') or b['game_id'] in saved or b['game_id'] in candidates:
                    continue
                # current submission: every ranking game (its losses show the live bot's mistakes); older ones: strong opponents only
                if (args.all_current and s is cur) or any(
                    relevant(p.get('agent_id')) for p in b.get('players', []) if not p.get('me')
                ):
                    candidates.append(b['game_id'])
        except ApiError as e:
            errors.append(f'battles {s.get("submission_id")}: {e}')
    for gid in candidates[: args.max_fetch]:
        try:
            _, log = api.request('GET', f'/games/{gid}', query={'format': 'json'})
            if save_game(build_game(gid, 'battle', log, league, rank_of, my_rank, fetched)):
                stats['battle'] += 1
                saved.add(gid)
        except ApiError as e:
            errors.append(f'game {gid}: {e}')

    # Test games of our current code against the strongest opponents not tested in the last 24 h
    if args.test_per_poll > 0 and cur:
        try:
            _, opp_data = api.request('GET', f'/challenges/{CHALLENGE}/opponents')
            recent = recent_test_agents()
            opps = [
                o
                for o in opp_data.get('opponents', [])
                if o.get('agent_id') is not None
                and not o.get('boss')
                and not o.get('me')
                and o['agent_id'] not in recent
                and o['agent_id'] != my_agent
            ]
            opps.sort(key=lambda o: (o.get('rank') is None, o.get('rank') or 0))
            if opps:
                _, sub = api.request('GET', f'/challenges/{CHALLENGE}/submissions/{cur["submission_id"]}')
                done = 0
                for o in opps[: args.test_per_poll + 4]:  # a few spares for opponents the API refuses
                    if done >= args.test_per_poll:
                        break
                    try:
                        tlog, reason = run_test(api, sub['code'], sub['language'], o['agent_id'])
                        if tlog is None:
                            errors.append(f'test vs {o["agent_id"]}: {reason}')
                            done += 1
                            continue
                        done += 1
                        gid = tlog.get('game_id') or 0
                        game = build_game(gid, 'test', tlog, league, rank_of, my_rank, now_iso())
                        if save_game(game):
                            stats['test'] += 1
                            saved.add(gid)
                    except ApiError as e:
                        errors.append(f'test vs {o["agent_id"]}: {e}')
                        if e.code == 'INVALID_OPPONENT' or e.status == 400:
                            continue  # not testable: try the next one, costs no test game
                        break  # test-game-running, rate limit or anything else: stop for this poll
        except ApiError as e:
            errors.append(f'tests: {e}')

    secs = time.time() - started
    line = (
        f'poll battle_new={stats["battle"]} test_new={stats["test"]} requests={api.requests} '
        f'seconds={secs:.0f} errors={len(errors)}'
    )
    for err in errors:
        line += f'\n    error: {err}'
    log_line(line)
    print(line.split('\n')[0], '| saved', stats, '| requests', api.requests, f'| {secs:.1f} s')
    for err in errors:
        print('  error:', err)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--once', action='store_true', help='one poll, then exit')
    mode.add_argument('--loop', type=int, metavar='SECONDS', help='poll every SECONDS until killed')
    ap.add_argument('--top', type=int, default=50, help='leaderboard size (default 50)')
    ap.add_argument('--test-per-poll', type=int, default=4, help='test games per poll, 0 disables (default 4)')
    ap.add_argument('--submissions', type=int, default=3, help='our current and previous submissions (default 3)')
    ap.add_argument('--battle-pages', type=int, default=3, help='battle pages of 100 per submission (default 3)')
    ap.add_argument(
        '--all-current', type=int, default=1, help='save every ranking game of the current submission (default 1)'
    )
    ap.add_argument('--max-fetch', type=int, default=40, help='game logs fetched per poll (default 40)')
    args = ap.parse_args()
    if args.once:
        poll(args)
        return
    while True:
        start = time.time()
        try:
            poll(args)
        except Exception as e:  # keep the loop alive whatever a poll hits
            log_line(f'poll crashed: {type(e).__name__}: {e}')
            print('poll crashed:', type(e).__name__, e)
        time.sleep(max(1.0, args.loop - (time.time() - start)))


if __name__ == '__main__':
    main()
