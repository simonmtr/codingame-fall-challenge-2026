# TryAngle Catch bot: CodinGame Fall Challenge 2026

My entry for the [CodinGame Fall Challenge 2026](https://www.codingame.com/) (game: *TryAngle Catch*). Final rank:
**262 of 1,047, Gold league**.

The bot code was written by coding agents (Claude and Codex) under my direction. I designed the workflow, the
evaluation (an exact local simulator, a parallel arena with Bradley–Terry ratings, paired online tests) and decided
what to keep, what to submit and what to throw away. I also compared the two agents (see below).

## The game in four sentences

Two players move units on a planar graph of up to 50 houses (nodes) whose edges form triangles. A house belongs to
whoever has strictly more units on it, and a player who holds all three corners of a triangle captures it and scores
1 point per owned triangle every turn. Using a triangle (spawn a unit on a corner, attack a neighbouring house, add or
remove a path) makes it neutral again, and it can only be recaptured after all your units have left its corners.
A stack dies when every neighbouring house is held by the opponent (a surround); the game ends after 200 turns, at 80%
of the triangles owned, or when one side is wiped out.

Exact rules, as implemented and verified: [`sim/engine.h`](sim/engine.h) and [`docs/LEARNINGS.md`](docs/LEARNINGS.md)
§1.

## Repository layout

| Path | What it is |
|---|---|
| `sim/engine.h` | Rules engine (C++). Replays 187 of 188 saved online games to the exact final score. |
| `bots/` | Current bot sources: `v6.cpp` (final line) = `growth.h` (base plan) + `bot9.h` (search); `frozen/` holds single-file snapshots the arena rated, `frozen/v6-r1.cpp` is the final bot's source. |
| `versions/` | Every earlier bot and every file submitted to CodinGame (`submitted_<id>_<name>.cpp`); see [`versions/README.md`](versions/README.md). |
| `arena/` | Local arena: a C++ HTTP server with a dashboard, parallel games, ratings, parameter evolution and a two-step submit button. |
| `batch/` | Batch engine: bots compiled into one process, thousands of reproducible games on all cores. |
| `sim/sim.cpp`, `sim/gauntlet.sh` | Two-executable match runner and opponent-pool gauntlet (the first local test setup). |
| `learn/` | Replay analysis tools (C++ and Python), agent briefs and logs of the strategy agents. |
| `tools/` | Single-file inliner for submissions, online A/B tests, ladder and top-game fetchers. |
| `topgames/`, `battles/`, `maps/` | Downloaded games of top players and our online test games (inputs to the analysis). |
| `docs/` | Results, learnings, feature list, backlog, game statements, and [`study-notes.md`](docs/study-notes.md). |
| `arena/data/` | The arena's raw logs: every game result (`results.tsv`), rating history, CodinGame ladder polls, submissions, events. |
| `work/` | Private copies of the repo in which the strategy agents worked (one folder per idea: opening, economy, cut, ...); compiled binaries left out. Results are summarised in `learn/strategies_log.md`. |
| `referee/` | Git submodule: the game's official referee ([`docs/referee.md`](docs/referee.md)). |

Languages: C++17 for the bot, the engine, the arena and the batch engine; Python 3 and shell for tooling.

## How to run it

Requirements: a C++17 compiler (clang or gcc), `make`, Python 3; `libcurl` for the arena.

```sh
make bot     # compiles the exact file submitted as the final bot to build/bot (reads the game on stdin)
make smoke   # builds the bot, a random bot and sim/sim, plays both seats of one map, fails on a crash or timeout
make arena   # then: arena/arena --no-ladder, and open http://127.0.0.1:8787
make batch   # then e.g.: batch/batch --games 200 v6:OPEN=1 v5r
```

The arena talks to the CodinGame API only for the ladder view and the submit button, with a token read from
`~/.config/codingame/token`; `--no-ladder` turns that off. No token or other secret is in this repository.

## How the final bot decides a move

The final bot is `v6` with `B9_PATHS=0 B9_W_STACK=-1 B9_W_TRI=14 B9_W_UNIT=16 OPEN=1`
([`versions/submitted_41645398_v6-open-nopath-tri14-unit16.cpp`](versions/submitted_41645398_v6-open-nopath-tri14-unit16.cpp),
source [`bots/frozen/v6-r1.cpp`](bots/frozen/v6-r1.cpp)). Each turn has a 50 ms limit (1,000 ms on turn 1); the bot
uses about 30 ms.

1. **Turn 1, opening plan (`OPEN=1`).** For ~820 ms the bot plays its own policy forward for 8 turns against an idle
   opponent, many times with different random seeds, branching from the best rollout so far. It keeps the line that
   ends with the most units + 0.9 × triangles + 0.1 × houses, then replays that line turn by turn until the real
   state stops matching the plan or an enemy unit comes within 2 steps.
2. **Base plan (growth loop, `bots/growth.h`).** A heuristic, ported from the game's Bronze boss and extended: pick the
   triangle whose three corners the nearest free units can reach fastest, then greedily plan more complete captures
   with the remaining units; idle units walk to the nearest house that still needs a unit; a random local search
   (10,000 single-unit mutations) maximises the number of completed captures (plus half a point per used triangle
   whose corners are vacated so it can be recaptured); with more than 10 units, owned triangles attack enemy stacks of
   5 or more; units about to be surrounded are
   re-routed; every owned triangle spawns a unit on the corner closest to the next capture.
3. **Opponent prediction.** The same growth loop is run from the opponent's side to guess their move.
4. **One-turn search (`bots/bot9.h`).** Variables: one per unit (stay or move to a neighbour) and one per usable
   triangle (nothing, spawn on one of three corners, or attack). Start from the base plan; score a candidate by
   simulating the whole turn (our move + predicted opponent move) in a bit-mask copy of the engine and evaluating the
   position. Hill-climb variable by variable (a change must win by `MARGIN` = 2), try group moves (surround an enemy
   stack, escape or reinforce a threatened stack), then iterated local search (random kicks + climb) until the time
   budget is spent.
5. **Evaluation.** Score difference + 14 × triangle difference + 16 × unit difference + 2 × house difference
   + 1.5 × (own corners held per capturable triangle)² (the same term for the opponent is subtracted), minus 8 per unit the opponent could surround next turn, minus 8
   per used triangle our own units still block, plus 1 per extra unit on a stacked house; units count less over the last
   30 turns.

Why not MCTS or a deeper search: the opponent's move space is huge (every unit and triangle at once) and a 30 ms
budget on CodinGame's slow machines allows only a few thousand turn simulations. A strong heuristic plan improved by
a one-turn search was the best use of that budget; none of the deeper variants we built (a 3-turn tree over whole-army plans,
rollouts of a policy for the next turn) beat it. Details in [`docs/study-notes.md`](docs/study-notes.md).

## The arena: how versions were compared

- **Games in parallel.** A pool of worker threads (`--jobs`, up to 16) takes jobs from a queue. Every matchup is
  played as a pair on the same random map, once from each seat, which cancels most of the map and seat advantage.
  Opponents are picked so each strategy gets games and each pair gets head-to-head games.
- **Fair time budgets.** CodinGame is about 7× slower than my laptop, so the arena divides every search budget by 7
  (`SPEEDUP=7`) and, since both bots of a game share a worker thread, measures the per-thread CPU clock
  (`CLOCK_THREAD_CPUTIME_ID`) rather than wall time. With 10 games in parallel this ran at about **300 games per
  minute**.
- **Fast screening.** The arena and the batch engine (`batch/`) can instead give each bot a fixed number of search
  evaluations per turn: games become reproducible from their seed and much faster. In that mode the arena's results
  log (91 minutes) peaks at about **1,250 games in one minute** between the real bots, at up to 10 games in parallel;
  the median minute was about 490 games.
- **Ratings.** Every 2 seconds the arena refits a **Bradley–Terry model** to all games of the current source versions
  (minorisation–maximisation, 200 iterations, a prior of one virtual draw against an average player so new versions
  don't start at ±∞), and reports each strength on the Elo scale (1500 + 400·log10 r) with a standard error from the
  Fisher information. It is a global refit, not incremental Elo updates, so game order doesn't matter. Editing a bot
  starts a new version, and games of the old one stop counting.
- **Why so many games.** A single game is close to a coin flip between similar versions. With n games and win rate p,
  the standard error is √(p(1−p)/n): at 100 games that is ±5 percentage points, so a 55% vs 50% difference is only one
  standard error. Resolving a 5-point edge at 2σ needs ~400 games; a 2-point edge, ~2,500. The dashboard shows ±2σ
  for that reason.
- **Local Elo is not the ladder.** Local opponents were all our own bots, so local gains overstated ladder gains (bot7
  and bot8 won 74% locally and ranked 229 and 232). Final decisions were made by the ladder and by paired online
  tests against real ladder opponents (`tools/ab.sh`).
- **Parameter evolution.** The arena can run a genetic loop over a bot's parameters (tournament selection on
  Elo − SE, crossover, log-normal mutation, retire the weakest well-tested member).

## Results

Ranks are league ranks read from CodinGame. Rows marked * were read from the arena's ladder log before the
submission reached 100% of its ranking games. Local win rates are against our own bots; ± is the 95% interval. Full
table: [`docs/RESULTS.md`](docs/RESULTS.md).

| Version | What changed | Local / online test | Ladder |
|---|---|---|---|
| bot3 | Port of the Bronze boss logic, tuned attacks | | Bronze → Silver; Silver 264/492 |
| bot3 + SAFE | Re-route units about to be surrounded | 57% ± 5 vs bot3 (400 games); units lost to surrounds 201 → 108 | Silver 275/509 |
| **bot4** | **bot3 plan + one-turn engine search** | **97% ± 2 vs bot3 (200); online paired 20–13 vs 37 Silver players, sign test p = 0.039** | **Silver 209/519** |
| bot5 | 6× faster turn simulation + iterated local search | | Silver 214/530 |
| bot6 | Formation movement (hold houses with few units) | **36% ± 13 vs bot5 (50): worse** | Silver 244/535 (replaced at 56%) |
| bot7 | Kill moves (group moves that surround enemy stacks) | 78% ± 13 vs bot5 (40) | Silver 229/538 |
| bot8 | Defence moves + endgame unit weights | 70% ± 14 vs bot5, 45% ± 15 vs bot7 (40) | Silver 232/539 |
| bot9 | Growth: spawn toward the next capture, plan several captures | 75% vs pool (200); bot8 74% | Silver 226/542 |
| bot_v2 | 3-turn tree over whole-army plans, refinement, macros | 76% ± 8 vs pool (100); bot9 75% | **Silver 256/650: worse** |
| v4r-blocked8 | Cycle-aware evaluation (`W_BLOCKED=8`: free used triangles quickly) | +360 Elo in the arena | Silver 265/651 (mixtop variant) |
| v4r speed rebuild (41638141) | Same strategy, distance cache and incremental scoring | | Score 0.0, 660/664. TODO: cause not recorded |
| v6-stack1 | Gold version: stacking bonus, per-thread CPU budgets | | Gold 202/407 |
| v6 + opening, no paths | Turn-1 opening plan, path actions removed from the search | Opening 62% vs v6; no paths 127–73 | Gold 136/407 at 51%* |
| **v6 final (41645398)** | Triangle weight 10 → 14, unit weight 12 → 16 | Triangle weight 14 alone: 137–100 vs previous (batch); unit 16 not recorded | Gold 173/407 at 20%*; **final 262/1,047** |

**Ideas that made the bot worse** (all measured, see [`docs/LEARNINGS.md`](docs/LEARNINGS.md) §3):

- Idle units stay put instead of wandering: 2%. Keeping 1–4 triangles unspent: 2–20%. Strict goal acceptance: 44%.
- Formation movement (bot6): 36%. Zone guards: cost growth (72% without them vs 58% with).
- Early expansion weights: 2–10%; units stopped growing.
- Whole-army plan trees (bot_v2): own plans grew too slowly (9 units at turn 15 vs 18). With bot9's plan added, it
  only matched bot9 locally and ranked worse on the ladder.
- Clearing every corner to pump triangles (`S_PUMP`): −770 Elo.
- Rollout lookahead with a policy for the second turn; opponent-model mixes under wall time (each evaluation got more
  expensive, so fewer of them).
- Path actions in the search: they only cost search time (removing them won 127–73).
- The Codex frontier planners: 0 wins in 140 games against v4r (below).

## Claude vs Codex

| | Claude | Codex |
|---|---|---|
| What it built | Everything except the frontier bots: engine, simulator, arena, batch engine, bot3 → bot9, bot_v2, v3–v6, analysis tools, docs | The frontier bots (`bots/frontier.cpp`, `frontier_planner.cpp`, `frontier_planner_v2.cpp`) and their log [`docs/agents_frontier.md`](docs/agents_frontier.md) |
| Result | The ladder line, from Bronze to Gold (final 262/1,047) | Not competitive: 3 wins, 6 draws, 591 losses in 600 games vs v4r; 0 wins in 140 games in later paired runs |
| Strengths seen | Fast iteration, exact engine (replays match online games), measured every change, kept a written record of failures | Careful, well-documented rejection of its own prototype; proposed a sound acceptance gate (held-out seeds, both seats, several opponents); fast code (0.9 ms per turn) |
| Weaknesses seen | Local gains often didn't carry over to the ladder (bot_v2, bot7/bot8) | Strategy never reached a working economy: units dispersed, no triangle income |

This was not a controlled comparison: the agents worked on different tasks, and Codex started a new strategy line
late, against a mature reference bot.
TODO: add how the work was split and prompted, and anything you noticed about the agents beyond what the repo
records (speed, cost, how much steering each needed).

## What I would do next

1. **Close several triangles at once.** Top players complete 5–7 triangles in one turn and spawn from all of them the
   next; we complete 1–3. A one-turn search with one-variable moves can't find that; it needs a multi-turn plan that
   gathers units on several triangles before closing them.
2. **Tune weights automatically** (CMA-ES over the parameter table, against a league of past versions) instead of by
   hand, with the ladder as the final check.
3. **A better opponent model**: the search assumes the opponent plays our own growth loop.
4. **Test sets that predict the ladder**: sparring bots that play like the top players (`bots/top.cpp` was a start).

## Open TODOs for the author

- Confirm that 41645398 was the final submission: it is the last one recorded, but the repo has no record after
  2026-11-05 and the contest ended 2026-11-09.
- Cause of the 0.0 score of submission 41638141; submission 41640576 appears in the ladder log but not in
  `docs/RESULTS.md` (which bot was it?).
- "Two evenings": the commits span 2026-11-03 to 2026-11-05.
- The Claude vs Codex notes.
