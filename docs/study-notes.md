# Design notes: the final bot and the arena

A walk through the final bot's decision logic and the arena. Line numbers refer to
[`bots/frozen/v6-r1.cpp`](../bots/frozen/v6-r1.cpp), the single-file source of the final submission
(41645398). The readable multi-file version of the same code is `bots/v6.cpp` + `bots/bot9.h` + `bots/growth.h` +
`sim/engine.h`.

Final parameters (set at the top of the submitted file): `B9_PATHS=0 B9_W_STACK=-1 B9_W_TRI=14 B9_W_UNIT=16 OPEN=1
LEAGUE=3`. Everything else is a default.

## 1. The big picture

```
turn input ──► v6::Bot::turn ──► turn 1: planOpening (rollouts, ~820 ms) ─┐
                                 turns 1..8: replay the plan while it holds ├─► command line on stdout
                                 otherwise: bot9::B9::turnStep ─────────────┘
                                     1. growth::Planner::bossTurn  → our base plan
                                     2. bossTurn from the opponent's side → predicted opponent move
                                     3. one-turn local search over unit and triangle variables
                                        (score = simulate the turn with the fast engine, then evaluate)
```

Three layers, each built on the previous one:

1. **A heuristic plan** that is good on its own (the growth loop, from the Bronze boss logic).
2. **A one-turn search** that only deviates from that plan when the simulated result is clearly better.
3. **An opening plan** that spends the generous first-turn budget (1,000 ms) on looking 8 turns ahead.

## 2. Rules you must know (`sim/engine.h`, same code at lines 34–390)

- `Game::nodeOwner(v)` (l. 207): a house belongs to a player whose units outnumber the opponent on **every**
  neighbour; otherwise to whoever has strictly more units on it; otherwise nobody.
- `surroundNodes()` (l. 218): once per turn, a stack dies if every neighbour of its house has more opponent units
  than own units. Whole stacks die at once, which is why stacking is risky and surrounding pays.
- `captureTriangles()` (l. 233): a triangle goes to a player who owns all 3 corners and is allowed to capture it
  (`can[p]`).
- `finalizeTurn()` (l. 243): recomputes `can[p]`: after a triangle was used (it is neutral), `can[p]` turns true only
  once **all** of p's units have left its 3 corners. Then surrounds, then captures, repeated until stable. Then every
  owned triangle scores 1 point.
- `canUse` / `useTri` (l. 257–264): only a triangle owned since the start of the turn can be used; attack and path
  actions cost 1 unit on each corner, a spawn is free. Using it makes it neutral.
- `runTasks()` (l. 329): actions resolve by type priority: attacks first (one per player per step), then moves, then
  spawns, then path actions, each group sorted by cost. This order is why a move and a spawn in the same turn interact
  the way they do.

**Economy in one line:** a triangle is a factory. Capture it (3 corners), spawn from it (it goes neutral), walk off
its corners, recapture it. The game is won by how many factories you cycle per turn.

## 3. `v6::Bot`: the outer layer (l. 1817–1961)

- **Constructor** (l. 1823): reads the `V6_PARAMS` table (l. 1781) from the environment and copies the overrides into
  the `bot9::B9` search object. `-1` means "keep bot9's default".
- **`turn()`** (l. 1917): a stall guard around `turnInner`. With `STALL > 0`, after that many `WAIT` turns it forces
  the base plan by setting `MARGIN` to infinity. `STALL=0` in the final bot, so it's off.
- **`turnInner()`** (l. 1925):
  - sets the time model: `CPUCLOCK` (per-thread CPU time) when `SPEEDUP > 1`, which only happens locally;
  - on turn 1 reads the map and calls `planOpening`;
  - turns 1..8: plays the stored line of the plan as long as the real state still `matches()` the planned state and
    (from turn 2) no enemy is near (`enemyNear()`). It still runs `b9.turnStep` with a budget of one evaluation, so bot9's internal state (turn
    counter, blocked triangles) stays in step;
  - otherwise stops following and calls `b9.turnStep`. On turn 1 without a plan, the search gets only the time left.
- **`planOpening()`** (l. 1866): until `OPEN_MS` = 820 ms (divided by `SPEEDUP` locally):
  - The first `OPEN_SEEDS` = 8 rollouts start fresh from turn 1 with different seeds.
  - After that, each rollout restarts from a random turn of the best rollout so far (a snapshot of bot + game) and
    replaces the tail if it ends better. This is a simple form of tree search over the bot's own random choices.
  - In rollouts the opponent is idle (`OPP_MODEL=0`), the search gets 900 evaluations per turn, and the planner 2,000
    mutations.
- **`rollout()`** (l. 1849): plays turns `from..8` with bot9 against an idle opponent in the engine and records the
  command line and predicted state of each turn.
- **`rolloutScore()`** (l. 1844): `units + 0.9 × triangles + 0.1 × houses held`. Units dominate because early growth
  decides the game (units at turn 10–15 predicted most results).
- **`matches()`** (l. 1902): our units per house and our side of every triangle equal the plan. The opponent is
  ignored; `enemyNear()` handles them.
- **`enemyNear()`** (l. 1909): BFS from our units; true if an enemy unit is within `OPEN_GUARD` = 2 steps. The
  idle-opponent assumption is only safe before contact.

Evidence: `OPEN=1` won 62% vs v6 under time budgets; units at turn 10 went from 18.4 to 19.9 (`docs/LEARNINGS.md`
§7.1).

## 4. `growth::Planner::bossTurn`: the base plan (l. 693–961)

Input: the turn's text. Output: a full command line. Steps, in order:

1. **Parse and distances** (l. 695–715): all-pairs hop distances by BFS from every house, recomputed only when the
   graph changed (speed only, same result).
2. **Attacks** (l. 723–754): with more than `ATK_UNITS` = 10 units, every owned triangle with a unit on each corner
   may attack the adjacent house with the most enemy units, if that is at least `ATK_OPP` = 5. Biggest kills first,
   at most `ATK_MULTI` = 3 per turn, never the same target twice. The spent units are removed from the pool.
3. **First capture** (l. 783–800): for every triangle I may capture, and each assignment of corners to the nearest free
   units, cost = max distance. Keep the cheapest: the triangle I can close fastest.
4. **More captures** (`GROWTH_MULTI`, l. 802–831): with the remaining free units, repeatedly add the triangle whose
   missing corners can be reached fastest. This plans several complete captures at once.
5. **Goals for idle units** (`GOALS=1`, l. 836–859): demand per house = units needed to win a corner of a capturable
   triangle, or to retake an enemy-held house. Idle units go to the nearest house with demand. Units on corners of a
   used triangle must leave (`mustLeave`) so it can be recaptured.
6. **Random local search** (l. 864–898): 10,000 mutations; each moves one unit's target to a random neighbour and
   keeps the change if `score()` doesn't drop. `score()` (l. 549) = completed captures + 0.5 per used triangle whose
   corners are all vacated. It is scored incrementally (only the triangles at the changed houses).
7. **SAFE** (l. 899–925): compute where every unit ends this turn; a unit whose destination would have every
   neighbour held by more opponent units is re-routed to its own house or another neighbour.
8. **Spawns** (l. 929–958): every owned triangle spawns, most threatened first (spending it before the opponent takes
   it). The corner is chosen to be nearest to the next capturable corner (`GROWTH_SPAWN`), ties broken by `score()`.
9. `move(from, target)` (l. 543) turns a target into one step along a shortest path.

This is a port and extension of the game's Bronze boss (`referee/config/level3/Boss.cs`). It is a strong economy
engine, and it is also the opponent model.

## 5. `bot9::B9::turnStep`: the search (l. 1464–1775)

1. **`parseState`** (l. 1430): fills `base` (a `Game`) from the turn input; records whether path actions exist.
2. **Weights for this turn** (l. 1472–1480): `ENDGAME=1` scales unit, threat and blocked weights down linearly over
   the last 30 turns (a late unit can't earn back its cost). `wasBlocked` marks triangles already used and still
   uncapturable at the start of the turn.
3. **Base plan**: `boss.turn()` → `mine` (l. 1482).
4. **Opponent prediction** (l. 1487–1492): `boss.turn()` on the input seen from the opponent's side, parsed into
   tasks.
5. **Variables** (l. 1495–1529):
   - one `Var` per **unit**: options = stay or each neighbour;
   - one per **usable owned triangle**: options = nothing, spawn on corner a/b/c, attack each enemy-occupied
     house adjacent to it (and path options, off in the final bot: `B9_PATHS=0`).
6. **Seed from the plan** (l. 1530–1550): set every variable to what the base plan does. The search starts at the plan,
   so the bot is never worse than the plan by its own evaluation.
7. **Scoring** (l. 1559–1595): `score()` builds our tasks from the variables, appends the predicted opponent tasks,
   and runs the turn. Normally on the **fast simulator** (`fRun` + `fFinalize` + `fEvaluate`, bit masks over ≤ 50
   houses in a `uint64_t`); with `FASTCHECK=1` it also runs the full engine and reports mismatches.
8. **`climb()`** (l. 1603): first-improvement hill climbing in random variable order: for each variable try every
   option and keep the best, but only if it beats the current value by `MARGIN` = 2. Repeat until no change or time is
   up. The margin keeps the plan unless the search finds something clearly better, which damps noise from the
   one-turn horizon.
9. **Group moves** (l. 1624–1757). One-variable moves can't find coordinated actions, so three generators propose
   multi-unit moves:
   - `genKills` (l. 1625): for each enemy stack, reassign units so we have the majority on **every** neighbour of it
     (a surround next turn).
   - `genDefence` (l. 1653): for each of my stacks that `threatenedUnits` says can be surrounded, try escaping to each
     neighbour, or reinforcing a neighbour so the opponent can't take it.
   - `genGroups` (l. 1696): capture and vacate groups; off in the final bot (`GROUPS=0`, it was neutral).
   Each group move is applied and kept if it beats the best by `MARGIN`, then climbed again.
10. **Iterated local search** (l. 1758–1771): until the budget (30 ms online) is spent: perturb the best solution
    (half the time a random group move, otherwise `KICK` = 2 random variables), climb, keep it if better by `MARGIN`.
11. **`build()` + `toCommands()`** (l. 1124, 1150): variables → tasks → the command string. Moves of several units
    along the same edge are merged into one `MOVE a b n`.

### `evaluate` / `fEvaluate` (l. 1075, 1380): the evaluation, with final weights

| Term | Weight | Why |
|---|---|---|
| score difference | 1 | the objective itself |
| owned triangles difference | 14 | income for the rest of the game |
| units difference | 16 | units become captures; one unit is worth more than one triangle, otherwise spawning looks like a loss |
| houses held difference | 2 | territory |
| per capturable triangle: (own corners held)² | +1.5 | rewards being 1 corner away; squared so 2/3 is worth much more than 1/3 |
| same for the opponent | −1.5 | |
| units the opponent can surround next turn (`threatenedUnits`) | −8 each | defence |
| used triangle still blocked by own units (`W_BLOCKED`) | −8 | leave used triangles so the factory cycles; +360 Elo in the arena |
| each extra unit on a stacked house (`W_STACK=-1`) | +1 | stacks resist majority takeovers |

Unit, threat and blocked weights shrink linearly over the last 30 turns (`ENDGAME`).

`threatenedUnits` (l. 1056): a unit on house h counts as threatened if, for **every** neighbour w of h, the opponent
already has the majority on w or has enough units one step from w (excluding h) to get it next turn. It is a cheap,
optimistic one-step threat test, not a search.

### Fast simulator (l. 1162–1416)

- `FastStatic` holds per-map data: neighbour masks, a next-hop table, corner masks per triangle.
- `FastState` holds units, owners and `can` flags in fixed arrays: no allocation per evaluation.
- `fFinalize` (l. 1347) is `finalizeTurn` in bit masks: "every neighbour held by the opponent" is
  `!(nbm[v] & ~adv[opp])`.
- Speed mattered more than cleverness. With a fixed time budget, the 2× faster search (same decisions) beat the
  old live code 130–70.

## 6. Timing

- Online limits: 50 ms per turn, 1,000 ms on turn 1. The search budget is 30 ms from reading the input; 35 ms timed out
  once (game 916718047), so 30 leaves room for overhead.
- CodinGame is about 7× slower than the laptop (2.0 ms vs 14.5 ms for the same turn), so local runs divide budgets by
  `SPEEDUP=7`.
- The `#pragma GCC optimize("O3")` at the top halves the online turn time (27 ms → 14.5 ms), because CodinGame
  compiles without optimisation.

## 7. The arena (`arena/arena.cpp`)

- `refillQueue()` (l. 521): picks a strategy with few games (or the focus strategy 70% of the time), then the opponent
  it has played least, and queues **two games on the same seed with seats swapped**.
- `worker()` (l. 556): up to 16 threads; bots are loaded as plugins (shared libraries), so a game is two objects in one
  thread with no process or pipe overhead.
- `recomputeRatings()` (l. 580), every 2 s: only games of the current source version, league and speedup count.
  Bradley–Terry by minorisation–maximisation: `r_i ← (W_i + 1) / (2/(r_i+1) + Σ_j N_ij/(r_i+r_j))`, normalised to a
  geometric mean of 1; the `+1` and `2/(r_i+1)` terms are the prior of one virtual draw pair against an average
  player. Elo = 1500 + 400·log10(r_i); standard error = 400/ln 10 / √(Fisher information).
- `evolveStep()` (l. 661): a genetic algorithm over a bot's parameters; fitness = Elo − SE (penalises lucky new
  members), keep the top 10%, retire the weakest member with enough games, tournament selection, crossover,
  log-normal mutation.
- The ship button (`shipPrepare` / `shipConfirm`): builds the single file, checks the 100,000-character limit,
  compiles it and plays one smoke game before it may be submitted.

## 8. Ten questions about the design

**1. Why a heuristic plan plus a one-turn search, and not MCTS or minimax?**
The branching factor is enormous: every unit and every triangle acts simultaneously for both players. In 30 ms on
CodinGame's hardware the bot gets a few thousand turn simulations. MCTS would spread those over a tree it can't
explore meaningfully, with random rollouts that play nothing like real games. Starting from a strong plan and
spending the budget on improving one turn uses every simulation on a move we'd actually play. The deeper variants I
had built all failed to beat it: a 3-turn tree over whole-army plans (bot_v2) only matched bot9 locally and ranked
worse on the ladder (256 vs 226), and a second-turn rollout lost 0–60.

**2. How confident are you that version B beats version A?**
For a win rate p over n independent games, SE = √(p(1−p)/n); at n = 400, ±2.5 points, so a 95% interval is about
±5. Games are paired (same map, both seats), which removes the map's variance. Online, bot4 vs bot3 against 37 real
players: the bots split 20–13, and on maps where exactly one of them won, bot4 won 8 and bot3 1; a two-sided sign test
gives p = 0.039. In the arena, the Bradley–Terry standard error gives the same answer for the whole pool; I treated
differences under 2σ as not settled. And local confidence isn't ladder confidence: the local opponents were all my own
bots.

**3. Why Bradley–Terry instead of ordinary Elo updates?**
Incremental Elo depends on game order and on the K factor, and with parameter variants that play thousands of games
it drifts. A full maximum-likelihood refit over all games is order-independent, uses every head-to-head result,
gives a standard error, and is cheap at this scale (recomputed every 2 s). The prior of one
virtual draw keeps a new strategy that has won all its 3 games from getting an infinite rating.

**4. Why didn't local improvements always show on the ladder?**
The opponent pool was all from my own bot family, so improvements that exploit that family's habits don't transfer.
bot7 and bot8 won 74% locally and ranked 229 and 232, worse than bot4's 209. I responded with paired online tests
against real ladder players, a sparring bot modelled on top players' style (`bots/top.cpp`), and by submitting early
and letting the ladder decide.

**5. How do you know the simulator is right?**
Replays: 187 of 188 downloaded online games replay to the exact final score when both players' recorded moves are fed
through `sim/engine.h`. The fast bit-mask simulator is checked against the full engine with `FASTCHECK=1` (0
mismatches), and speed work is checked by byte-identical `batch --trace` output on fixed seeds.

**6. Walk me through one turn of the search.**
Section 5 above: parse; base plan; opponent prediction; one variable per unit and per usable triangle, initialised to
the plan; score = simulate both sides' turn + evaluate; hill-climb with a margin of 2; try kill and defence group
moves; iterated local search with random kicks until 30 ms; output the best.

**7. What is `W_BLOCKED` and why was it the biggest single gain?**
After spawning, a triangle is neutral and can only be recaptured once all my units leave its corners. Units sitting
on those corners silently block the factory. The term subtracts 8 for every used triangle that is still blocked
after the simulated turn, so the search learns to step off corners. +360 Elo in the arena. Forcing it instead (clear
all corners every time, `S_PUMP`) lost 770 Elo: the search has to decide when cycling is worth it.

**8. What's the bot's biggest weakness, and what would you do next?**
Growth rate in the midgame. Top players complete 5–7 triangles in one turn and spawn from all of them the next turn
(3–4 spawns per turn); mine completes 1–3 (about 1.3–1.7). From turn ~12, most of my units sit on corners of used
triangles. A one-turn search that changes one unit at a time can't find "gather on six triangles, close them
together". Next: a multi-turn plan that sets up several captures at once, with weights tuned automatically
(CMA-ES) against a league of past versions.

**9. How do you stay inside the time limit, and how do you keep local tests fair?**
The search checks the clock before each evaluation and stops at 30 ms (limit 50). The first turn has its own budgets
(opening 820 ms, limit 1,000). Locally the machine is ~7× faster, so budgets are divided by 7; in the arena two bots
share a thread, so I measure per-thread CPU time instead of wall time, which keeps 10 parallel games fair. The batch
engine removes time entirely and uses a fixed number of evaluations, so its games are reproducible from the seed.

**10. What exactly did you do, and what did the agents do?**
The agents (Claude for nearly everything, Codex for the frontier bots) wrote the code. I set up the workflow:
the exact engine first, then the arena and batch engine as judges, then strategy work. I wrote briefs for the
analysis and strategy agents (`learn/ANALYST.md`, `learn/STRATEGY_BRIEF.md`), made each agent work in its own copy
of the repo and log results, decided what got submitted, and insisted every change be measured. That rule is why the
repo records the failures too. The Codex frontier line lost 591 of 600 games to the reference and was dropped; the
Claude line went from Bronze to Gold.
