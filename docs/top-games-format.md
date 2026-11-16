# Top games: storage format

Games of the best TryAngle Catch players, fetched from the CodinGame public API by `tools/top_games.py`, for
studying strong play and for replaying in the local engine (`sim/engine.h`). The fetcher writes them to `topgames/`
(not in the repository: it holds other players' games). Everything there is plain files; readers (scripts, the arena,
Claude) rely only on this format.

## Sources

The public API has no endpoint for battles between other players. Games come from:

- `battle`: ranking games of our submissions (`GET /challenges/fall-challenge-2026/battles`): every game of the current
  submission (`--all-current 1`), and for older submissions only the games kept when the
  opponent is among the top players (see `top.tsv`) or ranked above us.
- `test`: test games of our current submitted code against the strongest opponents
  `GET /challenges/fall-challenge-2026/opponents` offers (our league and below). They use the shared test game limit
  (10 per minute), so the poller uses at most `TEST_PER_POLL` (default 4) per poll.

## Files (in `topgames/`)

- `top.tsv`: the latest leaderboard snapshot of the top 50 players, overwritten each poll.
  Header: `rank	nickname	league	score	language	agent_id	fetched_at`
- `leaderboard.jsonl`: one line per poll: `{"t": "<ISO UTC>", "rows": [{"rank", "nickname", "league", "score", "agent_id"}]}`
  (top 50), to follow how the top moves over time.
- `games/<game_id>.json`: one normalized game (schema below). Never rewritten once saved.
- `index.tsv`: one line per saved game, append only.
  Header: `game_id	source	fetched_at	league	p0	rank0	p1	rank1	score0	score1	winner	turns`
  (`winner`: agent index 0/1, `-` for a draw; ranks are leaderboard ranks at fetch time, `-` if unknown).
- `poll.log`: one line per poll: time, new games per source, requests used, errors.

## Game schema (`games/<game_id>.json`)

```json
{
  "game_id": 916218598,
  "source": "battle",
  "fetched_at": "2026-11-04T18:40:00Z",
  "league": "Silver",
  "players": [
    {"index": 0, "nickname": "Alice", "agent_id": 123, "rank": 12, "me": false},
    {"index": 1, "nickname": "us", "agent_id": 41628885, "rank": 265, "me": true}
  ],
  "scores": [651, 620],
  "winner": 0,
  "map": {"nodes": "<game_options nodes=>", "edges": "<game_options edges=>", "units": "<game_options units=>"},
  "turns": [["MOVE 1 2 1;SPAWN 3 4 5", "WAIT"], ["...", "..."]]
}
```

- `map`: the raw `nodes=`, `edges=`, `units=` values of the game options, the same strings `Game::load` in
  `sim/engine.h` and `tools/replay_extract.py` read.
- `turns[i]`: the stdout of agent 0 and agent 1 in game turn `i + 1` (`""` when the agent printed nothing).
- `agent_id`: as in the log; ours is -1 only in test games.
- `scores`: final scores from the log (`-1` for a player that lost by timeout or crash).
- `winner`: index of the winner from `ranking`, or `null` for a draw.
- Unknown values are `null`, never left out.

## Rules for the poller

- Read the token from `~/.config/codingame/token`; never print it.
- Never submit, never change the IDE code; test games only with our current submitted code.
- Respect the `RateLimit` headers; stay under half of the request limit (the arena polls too).
- Skip games already in `topgames/games/`; write each game file atomically (temp file, then rename).
