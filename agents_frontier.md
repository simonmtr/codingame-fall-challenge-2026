# Frontier planner work log

This file tracks original strategy experiments for `bots/frontier_planner.cpp`.
The arena's genetic population adjusts the planner's numeric weights; this log
records strategy-logic changes and evidence separately from those weight runs.

## Baseline

- The initial planner scored whole-triangle targets, assigned at most one unit
  to each missing corner, and kept a persistent target.
- It also tried to pump every owned triangle and evacuate its units on the next
  turn. That made it give up too much map control and did not coordinate
  evacuation, re-entry, target progress, and defense as one plan.
- A prior paired batch benchmark against `v4r-blocked8-mixtop` recorded 3 wins,
  6 draws, 591 losses in 600 games; against `top`, 6 wins, 32 draws, 562 losses.
- The live weight population had about 100 tested candidates, with its leading
  Elo near 1240 versus roughly 2500 for the leading v4r candidates. Direct
  head-to-head samples were sparse, so those ratings are not a clean matchup.

## Current investigation

- Verified in `sim/engine.h` that a node is owned by unit majority, or by a
  complete majority among its neighbors when the local counts are tied.
- Verified that a spawn neutralizes its triangle, while the triangle can only
  become capturable again after all units of that side leave its three corners.
- The replacement strategy is being built around complete-state simulation and
  marginal action value: coordinate movement, triangle production, attacks,
  node exposure, and recoverable spawn cycles in a single turn plan.

## Changes and results

### Complete-state greedy planner prototype — rejected

- Replaced the earlier triangle-target loop in `bots/frontier_planner.cpp` with
  an exact engine-state evaluator for incremental adjacent moves, attack/spawn
  choices, and movement exposure. The first version's action scoring still
  rewarded scattered local progress instead of coordinating units into a
  complete capture campaign.
- The first paired run against `v4r:B9_OPP_MIX=5,B9_W_BLOCKED=16` was 0 wins,
  4 draws, 76 losses in 80 games (average score margin −0.9 to 89.3). Traces
  showed units dispersing toward unrelated targets and failing to establish
  triangle income before the opponent captured them.
- A follow-up revision cut the candidate movement breadth, focused partial
  triangle value on the best front, added one-turn surround risk, and replaced
  dynamic sorting/allocation with bounded arrays. It built, but a paired
  60-game run against the same v4r configuration was still 0 wins, 2 draws,
  58 losses; average game length was 26.1 turns and planner time averaged
  0.887 ms per turn. The speed is acceptable; the strategy is not.
- Decision: do not treat this planner or any of its weight variants as an
  improvement. The 135 arena entries sourced from `bots/frontier_planner.cpp`
  have been retired, and arena evolution for this base has been switched off.
  No further candidate should enter rated/live play until it passes the
  validation gate below. The arena's pause state was left as it was.

### v4r import and performance notes

- `bots/v4r.cpp` includes `api.h` and `bot9.h`. `api.h` brings in
  `sim/engine.h`; `bot9.h` uses the generated `growth.h` and `topstyle.h`
  modules plus standard-library headers. The arena's inliner resolves this
  local include chain; no external package imports are involved.
- v4r defaults to the bot9 search path (`S_BOT9=1`, `S_SEARCH=0`). Its
  configured budget is 28 ms, while bot9's own default is 35 ms; official mode
  uses a time budget and arena/batch mode normally uses `ITERS=100` with
  `B9_EPI=9` (900 fixed evaluation iterations) and the fast simulator enabled.
  `FASTCHECK=1` is available for checking the fast simulator against the exact
  engine and is disabled by default.
- The assembled/minified single-file source measured about 97,969 characters
  for `v4r-blocked8-mixtop` and 97,934 for `v4r-blocked16`, below the app's
  100,000-character ship limit by only about 2,000 characters. Preserve that
  headroom when touching the import chain.
- The current Frontier source is 237 lines / 11,657 bytes; v4r's local source
  is 738 lines / 43,301 bytes before its imported modules. Fewer lines do not
  establish strategic quality; the paired results above reject the current
  prototype regardless of its lower per-turn cost.

### Candidate acceptance gate

1. Keep development seeds disjoint from validation seeds and compare against
   the same opponent versions, both seats, and identical arena settings.
2. First confirm a plausible gain in a small diagnostic batch and inspect
   representative replays for unit economy, capture chains, and loss causes.
3. Require a statistically credible improvement over the current reference
   on held-out seeds across multiple opponents, including strong v4r and
   ladder entries, while tracking per-turn runtime and timeout rate.
4. Only then add a small, clearly labeled candidate cohort to the live arena;
   freeze the source/version used so a later edit cannot silently change the
   result being evaluated. Keep all failed candidates and measurements in
   this log rather than selecting on a single Elo or seed set.

### Repository state recorded for this pass

- Updated `bots/frontier_planner.cpp` with the rejected complete-state greedy
  prototype described above.
- Updated `arena/data/config.txt` through the arena API to set `evoOn=0`, and
  retired all 135 strategy entries sourced from that file. Existing reference
  strategies were left as-is; the arena remains paused while no Frontier bot
  has passed the improvement gate and is eligible to play.
- Added this performance review and the failed measurements here. No new
  candidate benchmark was launched after the user's instruction to establish
  improvement before running it in the arena.
