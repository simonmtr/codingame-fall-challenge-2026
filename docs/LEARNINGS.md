# Learnings (Bronze → Silver → Gold, as of 2026-11-05)

Everything we learned about TryAngle Catch bots so far. Read this before starting a new bot. Detailed numbers:
`RESULTS.md` (ladder and online tests), `agents_frontier.md` (rejected frontier planner).

## 1. Rules that matter (verified in `sim/engine.h`, replays match online games exactly)

1. A house is owned by the player with strictly more units on it, or by the player who owns every neighbour.
2. A unit is killed when every neighbour of its house is owned by the opponent (surround). Surrounds kill whole stacks.
3. Owning all 3 corners of a triangle while eligible captures it; +1 point per owned triangle after every turn.
4. Using a triangle (spawn, attack, add path, remove path) makes it neutral. The user can capture it again only after
   **all** its units have left all 3 corners (or the opponent captured it in between).
5. Attack / add path / remove path cost 1 unit on each corner, and those units must have been there the whole turn.
   Spawn is free. Only one attack and one path action per player per resolution step; attacks resolve first, then
   moves, spawns, add path, remove path (`runTasks`).
6. Game ends at 200 turns, at ≥ 80% of triangles owned, when a player has no units and no triangles, or when nobody can
   score any more.

## 2. What works

1. **Growth economy** (`bots/growth.h`, bot9): spawn toward the next capture, plan several complete captures at once.
   Units at turn 15 decide most games (our early-plan bots that grew to 9 units instead of 18 lost everything).
2. **One-turn engine search over per-unit and per-triangle variables** (bot4 → bot9): start from the growth plan, keep it
   unless the search beats it by `MARGIN`. bot4 vs bot3 at equal budget: 97%.
3. **Kill moves** (group moves that surround enemy stacks): bot7 vs bot5 78%.
4. **SAFE / threat term**: re-route units about to be surrounded (57% locally, units lost to surrounds 201 → 108).
5. **Cycle-aware evaluation `W_BLOCKED=8`**: penalise used triangles that stay blocked by our own units one turn later,
   so units leave and the triangle can be re-captured. +360 Elo locally, best single change of v4.
6. **Speed is strength** at a fixed time budget: the 2× faster V5 search (same decisions) beat the live code 130–70.
7. **Exact simulator**: the engine replays 187/188 online games to the exact final score. Trust it.

## 3. What does not work (tried, measured, rejected)

1. Idle units stay instead of wandering (2%), keeping 1–4 triangles unspent (2–20%), strict goal acceptance (44%).
2. Formation movement / holding houses with few units (bot6, 36%). Zone guards (cost growth).
3. Early expansion weights (`EXPAND`: houses and corners weigh more early): 2–10%, units stopped growing.
4. Whole-army plan trees from our own plan generators (bot_v2): plans grow too slowly. Adding the bot9 plan to the tree
   only matched bot9 (macros 76% vs bot9 75%) and ranked worse on the ladder.
5. Target-state planner (bot10), frontier planner (0 wins in 140 games vs v4r), top-style sparring bot (weak).
6. Clearing all corners to pump triangles (`S_PUMP`): −770 Elo. Short spawn cycles are good only when chosen by the
   search (W_BLOCKED), not forced.
7. Rollout lookahead (second turn by a policy): lost 0–60, the policy did not match what the search would play.
8. Opponent model mixes (top-style opponent inside the search, `OPP_MIX`): good at a fixed evaluation count, bad under
   wall time (−6–94) because each evaluation got more expensive.
9. Local self-play Elo over-states gains: bot7/bot8 74% locally, ranked 229/232. Only the ladder and paired online
   test games settle it.

## 4. Testing method

1. Arena (`arena/`, http://127.0.0.1:8787): plugins, Elo with ±2σ, head to head, ship button (prepare → confirm).
2. Elo is relative to the pool (mean ≈ 1500); numbers are not comparable across pools.
3. Same-decision check for speed work: `batch/batch --trace` on fixed seeds must be byte-identical, `FASTCHECK=1` 0
   mismatches. Speed work must never change decisions unless intended.
4. Fixed evaluation counts (`ITERS > 0`) hide the cost of extra computation; compare variants under time budgets
   whenever their per-evaluation cost differs.
5. Judge new versions by ladder rank and online test games; submit early after a smoke test (≥ 1 hour of ranking games).

## 5. Performance

1. CodinGame is ~7× slower than this Mac for our code (local −O2 2.0 ms vs online O3 14.5 ms on the same game; without
   the `#pragma GCC optimize("O3")` line 27 ms). Arena `SPEEDUP=7` divides the budget accordingly.
2. Limit 50 ms per turn (1000 ms first turn). A 35 ms search budget timed out once (game 916718047, turn 25); 28 ms is
   safe. Measure budgets with `learn/timereplay <bot> < maps/game_916718047.txt` (ms per turn on a real game).
3. What made the search fast (V5, identical decisions, ~2× faster):
   1. Allocation-free search: member buffers reused, tasks passed by const reference, no `std::map` in move building.
   2. Bit-mask simulator (`FS.tm[t]` corner masks, owner masks `own0 = S0 | (a0 & ~S1)`), bitwise finalize/evaluate.
   3. Growth planner: distance cache and incremental (delta) mutation scoring, 2.44 → 2.01 ms per turn.
4. Ship size limit 100,000 characters; v4r/v5r builds are ~98,500, so new code needs cleanup first (strip comments,
   dead options).
5. Plugins don't run `main()`: params baked by `setenv` in ship files are ignored in plugin mode; pass them explicitly.
6. Wall-time budgets and parallel games: with more games than fast cores, every bot gets less search and results get
   noisy. Both bots of a game run in the same arena worker thread, so v6 counts per-thread CPU time
   (`CLOCK_THREAD_CPUTIME_ID`) whenever SPEEDUP > 1: 10 parallel games, ~300 games/min, budgets stay fair.
7. Never print anything but commands on stdout (opponents can read debug output in replays).

## 6. Top players in Gold (scan of 2026-11-05, 185 games incl. 29 Gold games, `topgames/`, fetched by `tools/top_games.py`, not in the repository)

Group means from replays in `sim/engine.h` (`learn/replay`); top10/top50 = leaderboard rank, us = our live bots.

| | t5 units / houses | t10 units / houses | t15 units / houses | stack (units per held house) t10 | spawns by t15 | distinct triangles by t15 |
|---|---|---|---|---|---|---|
| top10 | 11 / 10 | 26 / 16 | 36 / 21 | 1.48 | 36 | 18 |
| top50 | 9 / 9 | 23 / 14 | 35 / 23 | 1.56 | 36 | 20 |
| others | 8 / 8 | 17 / 11 | 23 / 12 | 1.43 | 22 | 12 |
| us | 9 / 11 | 18 / 14 | 23 / 15 | 1.28 | 22 | 14 |

1. **Nobody uses paths.** 0 `ADD_PATH` / `REMOVE_PATH` in all Gold games, top players included; attacks are rare too
   (0–6 per game). Gold is still decided by the Silver economy.
2. **Spawn rate after turn 6 is the gap.** Top players keep 3–4 spawns per turn through turn 13; ours drops from 2.3 at
   turn 6 to ~1.3 by turn 12. Their reuse gap per triangle is the same as ours (median 4 turns); they simply cycle
   more distinct triangles (18–20 vs 14), i.e. they hold more territory with the units they have.
3. **We spread too thin.** We hold more houses than our units justify (t5: 11 houses with 9 units) with stacks of 1. At
   contact, opponents with stacks of 2 take our houses by majority, our triangles fall to 0, and units get surrounded
   (game vs player85, rank 35: turn 5 us 22 houses / 17 units, them 10 / 18; turn 7 our triangles 0, turn 20 we are
   eliminated). Top players stay at 1.5–1.6 units per held house from turn 8 on.
4. Games are short: elimination or 80% domination around turn 15–45; the first 15 turns decide.
5. **Our spawn rate is the gap, not the stacks** (9 games vs rank 4-39, 2026-11-05 run 1): top 3.4 spawns per turn
   t6-13 and 26 units at t10, us 1.3 and 16; stack t10 1.56 vs ours 1.62. We lost all 9.
6. A one-turn evaluation must value a unit above a triangle (W_UNIT 14 > W_TRI 10), otherwise spawning looks like a
   loss: the sparring bot `top` went 0/40 -> 7/40 vs v6 and its spawns 1.1 -> 1.5 per turn.
7. **Game logs miss stdout on many turns** (`""` for a player, winners too) and every loser scores -1: a replay is only
   valid up to the first empty turn, and -1 is no timeout signal (`learn/losses.py`).
8. Live losses of v6-stack1 (15 of 54 games, 2026-11-05): 7 out-grown by t10, often an early stall (turns 2-6, 0 triangles,
   half the units idle), e.g. 917125286 (units t10 11 vs 21).
9. **Top players complete triangles in bursts** (2026-11-05 run 3, 11 tests vs rank 12-23, all lost): 5-7 triangles in
   one turn, all spawned the next; we complete 1-3 per turn. Spawns t6-13 3.2 vs 1.65, units t10 26.5 vs 19.7.
   Live losses: 17 of 27 out-grown, usually even at t5 and behind by t10.
10. **Top players hold ~2x the triangles each turn** (2026-11-05 run 4, 6 tests vs rank 19-28 + 1 battle): 3.1 vs 1.7
   held per turn t5-14, with fewer houses per unit (0.65 vs 0.78) and the same share of units moved (~65%). Raising
   W_TRI 10 -> 14 on v6 open-nopath won 137-100 in batch (arena variant `v6-open-nopath-tri14`).

## 7. Strategy agents (2026-11-05, details in `learn/strategies_log.md`)

1. **Opening plan on turn 1 works** (`OPEN=1`, 62% vs v6 under time budgets): rollouts of our own bot for 8 turns vs an
   idle opponent, follow the best plan until an enemy unit is within 2 steps. Units t10 18.4 → 19.9.
2. **Path options in the search only cost time**: v6 without them (`B9_PATHS=0`) beats v6 127-73 at equal time; at equal
   evaluation counts it is even. Path attacks (cuts) rarely exist (4 of 1500 turns) and don't pay; new paths cost 3 units
   + a spawn and take ~7 turns to pay back. Gold = Silver economy.
3. **Evaluation and growth-planner tweaks don't move growth** (cycle, frontier, economy agents): the one-turn search with
   one-variable moves overrides them. Root cause: from turn ~12, 13-16 of ~20 units sit on corners of used triangles;
   the planner plans 10-12 captures but 0-1 happen per turn. Top players complete 5-7 triangles in one turn and spawn them
   all the next. Group moves (`B9_GROUPS`) were neutral so far. Next: a multi-turn plan that closes several triangles
   at once.
4. Timing: turn 1 ends `OPEN_MS`/`B9_FIRST_MS` (online ms) after the turn starts, ~850 ms online (limit 1000); later
   turns `B9_BUDGET_MS` 30 → ~37 ms online (overhead after the budget ~6 ms online; 35 timed out once).
