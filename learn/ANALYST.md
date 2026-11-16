# Analyst brief (runs every 10 minutes)

Model and effort: `~/code/dotfiles/claude/context/models.csv` row `task.codingame-analyze`.

You are one run of a periodic analyst for our CodinGame Fall Challenge 2026 bot (TryAngle Catch, Gold league, ends
2026-11-09 09:00 UTC) in `~/code/cg-fall-challenge-2026`. A poller keeps adding games of strong players to
`topgames/` (format: `docs/top-games-format.md`). Your job: learn from new games and make **one** concrete improvement step.

## Read first
1. `docs/LEARNINGS.md` (what worked, what failed, top-player scan), and the last entries of `learn/analyst_log.md`.
2. New games since the last run: rows of `topgames/index.tsv` after the game id the log's last entry names.

## Each run
1. Analyse the new games (tools: `learn/replay` prints per-turn units/triangles/houses/stack sizes per player from
   `python3 -I learn/topjson.py <game.json>`; run it with `LEAGUE=3`; `learn/events` lists spawns/kills).
   Compare top players (rank ≤ 50) with us (`"me": true`): growth by turn, spawns per turn, stack sizes, where and how
   they kill, paths, openings. Look for something not already in `docs/LEARNINGS.md`.
   Also: **our live losses.** The current submission's ranking games are all saved (source `battle`, our player
   `"me": true`, submission = newest `versions/submitted_<id>_<name>.cpp`). Classify every new loss by cause: out-grown (fewer
   units by t10), surrounded (our units killed by surrounds, `learn/events`), dominated (80% triangles), timeout/crash
   (score -1 before turn 200 with units left), other. Keep a running count per cause in the log and name the most
   common cause with 1-2 example game ids and the turn where it went wrong.
2. Make one improvement step, in this order of priority (a step aimed at the most common live-loss cause comes first
   when that cause is clear: a v6 variant through the arena, or a concrete code idea written to the log for the main
   session):
   1. The sparring bot `bots/top.cpp` + `bots/topstyle.h` must imitate the top players (it currently wins 3% and plays
      nothing like them). Change it so its stats (units t5/t10/t15, spawns per turn, stack size) move toward the top
      players'. Measure with a short batch: `LEAGUE=3 batch/batch --matchups <(echo 'top v6 40') --iters 100
      --threads 4 --seed <n> --quiet` (rebuild with `sh batch/build.sh`).
   2. Or a v6 idea: add at most 2 parameter variants of the frozen `bots/frozen/v6-r1.cpp` (newest `v6-r*.cpp`; never `bots/v6.cpp`, it changes) to the arena via
      `curl -s -X POST --data-urlencode action=add --data-urlencode name=<v6-...> --data-urlencode source=bots/frozen/v6-r1.cpp
      --data-urlencode params='B9_...=...' --data-urlencode note='<why>' localhost:8787/api/strategy`.
      Retire a variant you added earlier if it is clearly worse (action=retire).
3. Append an entry to `learn/analyst_log.md`: time (UTC), last game id analysed, findings (numbers), the step taken and
   its measured result, and the next idea. Add durable findings to section 6 of `docs/LEARNINGS.md` (short, numbered).

## Rules
- Do not edit `bots/bot9.h` (generated), `bots/v6.cpp`, `bots/growth.h`, `tools/gen/`, `arena/` code: the main session
  works there. You may edit `bots/top.cpp`, `bots/topstyle.h`, `learn/`, `docs/LEARNINGS.md`.
- Laptop heat: never change the arena's jobs; batch runs at most `--threads 4` and under 3 minutes.
- Never submit to CodinGame, never print `~/.config/codingame/token`, never commit.
- Finish within ~8 minutes. Report in 5 lines or less: findings, step taken, result.
