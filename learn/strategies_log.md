Each strategy agent worked in its own copy of the repository (one per idea; the copies are not kept). File paths
below are relative to that copy; the arena's logs in `arena/data/` name the copies `work/<idea>/`.


## frontier (2026-11-05): hold territory robustly (stacks at the border, contiguous growth)
Work copy: frontier. New params (defaults = v6, traces byte-identical): `G_BORDER` (growth.h: bit 1 idle units
reinforce our corners of owned / half-held triangles with an enemy within `G_BORDER_DIST` (2) to `G_BORDER_STACK` (2)
units and keep that target through the mutation; bit 2 spawns go to such a corner first), `G_CONTIG` (captures next to
held houses first), `B9_W_BORDER` (eval: our unit-held corner of an owned / >=2-corner triangle the opponent can tie
next turn; tools/gen/bot9_post.py). Batch vs v6 (league 3, iters 100):
- G_BORDER=1 28-30, 12-18; G_BORDER=2 15-23; G_BORDER=3,DIST=1 20-18; G_CONTIG=1 21-37; W_BORDER=1 18-20, 2 28-30,
  5 19-39. All neutral or worse; the search overrides most planner changes, stats barely move.
- B9_W_HOUSE=1 (held-house weight 2 -> 1): 29-9, 42-34, 41-33, 42-38 = 154-114 (4 seeds, 280 games). 0.75: 37-38,
  0.5: 17-21, 1.5: 31-44. Stats (vs v6 in the same games) t10 units 18.4 vs 17.9, stack 1.48-1.55 vs 1.39-1.44 (top
  1.48-1.56), spawns by t15 +1-2; held houses fewer (t10 11-13 vs 13). With G_BORDER=1: 39-35.
- Arena: `v6-frontier-house1-border` (B9_W_HOUSE=1 G_BORDER=1). `v6-house1` (same as my house1) already existed, so
  my duplicate `v6-frontier-house1` is retired.

## economy (2026-11-05): next-turn income eval terms — rejected (no growth effect)
Idea: the one-turn search undervalues future income; add eval terms for it. Files: `tools/gen/bot9_post.py`
(shared `econ()` helper called from both `evaluate` and `fEvaluate`, FASTCHECK 0 mismatches, defaults byte-identical
traces), `bots/v6.cpp` params `B9_W_NEXT` (triangle missing one empty corner next to a spare unit, credit
capped by those units), `B9_W_UNUSED` (owned at turn start, still unused), `B9_W_IDLE` (unit not on/next to a corner of an
owned or capturable triangle), `B9_W_GROW` + `B9_GROW_TURNS` (extra W_NEXT weight decaying to 0 by turn 20).
`batch/batch.cpp`: `STATS=1` prints units/houses/spawns/triangles at t5/10/15 per spec (agg script idea).
Results (league 3, iters 100, vs v6): first W_NEXT (any missing corners reachable) =5: 1/40, =2: 11/40 — units hover next
to many almost-triangles instead of committing. Revised W_NEXT=3: 12/40, GROW=2/5: 15/40, 14/40 (spawns by t15 21/18 vs
23.6). Small weights (W_NEXT 0.5/-1, IDLE 0.5/1, UNUSED ±1, combo): 25–31/60, all noise; growth stats unchanged (v6
t5/t10/t15 units 7.0/17/23, spawns 4/14/22.6; variants within ±0.5). UNUSED has no effect: the search already spends
every owned triangle, so lost spawns are not the gap. Takeaway: eval terms only make the search leave the growth plan;
the spawn-rate gap sits in the growth planner (which triangles it targets), not in the one-turn evaluation.
No arena strategies added.

## cycle (growth planner: cycle more triangles), 2026-11-05
Idea: keep 3+ spawns/turn through t15 by cycling more triangles in `bots/growth.h`. Work copy: cycle (params in
`bots/v6.cpp`, defaults byte-identical to v6 by `--trace`; batch has `STATS=file` and `TURNDUMP=1`, `stats.py`).
Diagnosis (TURNDUMP, v6 self-play): from t12 ~15 of 20 units sit on corners of 6-8 used (blocked) triangles while the
planner "plans" 10-12 complete captures; 0-1 captures per turn. Units clog the used region; the one-turn search
can't vacate a triangle (needs all its corner units to move together; single-variable moves gain nothing).
Params tried (all vs v6, LEAGUE=3, iters 100, 150-200 games): CYC_VACATE=1 (spawned triangles count as used, units
leave now) 42%; CYC_AVOID=k (key penalty per blocked corner) 1: 48%, 2: 45%, 4: 40%; CYC_SPAWN=1 (spawn next to an
unplanned missing corner) 57%/n.s.; CYC_BLKW=1/2/3 (mutation score for vacated used tri) 44-50%; CYC_KEEP=1/2/3 (plan
stickiness) 50/45/45%; CYC_VACATE=2 exodus (move the last CYC_EX units off a used triangle together) EX=1: 56%, 51.5%;
EX=2: 33%; EX=3: 25%. Exodus cuts blocked tris 7 -> 3 but captures don't rise. No variant moved spawns/turn (t6-10 ~2.3,
t11-15 ~1.8, units t15 ~26 for all). Conclusion: blocking is a symptom; the bottleneck is coordination of the next
captures, not planner key/tie-breaks. No arena strategy added.

## addpath (2026-11-05): grow income with ADD_PATH triangles
- Potential (`tools/addpath/linkstat`): per map 29 triangles, 45 linkable pairs, 35 of them create >= 1
  triangle, 12 create 2 (100 batch maps and 297 topgames maps alike).
- Changes (all in the addpath copy, defaults = v6 byte-identical, checked with `--trace`): `tools/gen/bot9_post.py` +
  `bots/v6.cpp` params `B9_W_NEWTRI` (eval value per triangle our path creates), `B9_NEWTRI_TURNS`, `B9_PATH_MACRO=N`
  (group move: ADD_PATH creating >= N triangles we hold + one unit staying on each corner), `B9_PATH_FIX` (see below);
  `batch/batch.cpp` prints growth stats per side (units/spawns t5/t10/t15, distinct spawn triangles, ADD_PATH/game).
- Bug found: v6's slow evaluate skips the W_BLOCKED penalty whenever the triangle list changes, i.e. every path gets a
  hidden bonus (v6 issues ~0.2 ADD_PATH/game because of it). With PATH_MACRO and no fix: 3.5 paths/game, 11/40 vs v6.
- Results vs v6 (league 3, iters 100): PATH_FIX=1 31-25 (seed 101) + 54-46 (seed 301) = 85-71, paths 0.07/game, growth
  stats unchanged (units t5/t10/t15 7.0/18.1/25.0 both). Path macros with fix: 0.2-0.5 paths/game, 48-52 % at best;
  forcing early paths (W_NEWTRI 60-80, turns <= 8-10) 28-32 and 23-37, units t10 17.0 vs 18.0. Mechanics work (the 2
  new triangles spawn the next turn), but 3 units + the lost spawn take ~7 turns to pay back: no growth gain.
- Arena: `v6-addpath-fix` (B9_PATH_FIX=1).

## opening (turn-1 opening plan, 2026-11-05)
- Idea: spend the 1000 ms first turn on rollouts of our own bot (bot9 copy, opponent idle, OPP_MODEL=0) for turns
  1..K=8; score units + 0.9 owned triangles + 0.1 held houses at turn K+1; 8 fresh seeds, then branch from a random
  turn of the best rollout with a new seed. Follow the plan's command lines while our units/triangles match the
  prediction exactly and no enemy unit is within 2 steps of ours; then v6 for good.
- Files: `bots/v6.cpp` (params OPEN, OPEN_K, OPEN_MS=700 online /SPEEDUP, OPEN_N (ITERS mode),
  OPEN_EVALS=900, OPEN_MUT=2000, OPEN_SEEDS, OPEN_GUARD=2, OPEN_WT, OPEN_WH), `bots/growth.h`
  (Planner::mutLimit, 0 = MUTATIONS), `batch/batch.cpp` (GSTATS=1: units/tris/houses/spawns at
  t5/8/10/15 on stderr). OPEN=0 traces byte-identical to v6.
- Plan matches reality always (exact sim); contact ends it at turn 5 (25%), 6 (38%), 7 (22%), 8 (11%).
  ~15 rollouts in 100 ms locally (max 111 ms = ~780 ms online).
- Time mode (SPEEDUP 7, CPU clock) vs v6: 37-21 (seed 11), 40-20 (seed 41, EVALS 900), 58-42 (seed 61) = 135-83 (62%).
  ITERS 100 mode: 30-10, 37-21; GUARD=1 28-32 (time), K=6/K=10 33-25 each.
- Stats seed 61, 100 games, OPEN vs v6: units t5 7.3/7.2, t8 14.9/14.4, t10 19.9/18.4, t15 26.1/24.0;
  spawns by t15 26.3/24.4; houses t15 16.8/15.2. t5 is unchanged (first turns nearly forced); gain from t8 on.
- Arena: `v6-opening-roll` (OPEN=1).

## cut (2026-11-05): make REMOVE_PATH attacks pay
- Changes (the cut copy, defaults = v6 byte-identical, checked with `--trace`): `tools/gen/bot9_post.py` + `bots/v6.cpp`
  params `B9_W_CUT` (per opponent triangle our cut destroys, slow eval), `B9_W_CUTOWN` (per own one), `B9_CUT_FILTER=1`
  (REMOVE_PATH options only on an edge of an opponent-owned triangle, or next to an enemy stack with CUT_KILL),
  `B9_CUT_KILL=1` (kill macros: cut edge a-e of enemy stack e, outnumber its other neighbours), `B9_W_CUTPOT` (opponent
  triangle sharing a node with our fully occupied triangle = cut possible next turn), `B9_PATH_OPTS` (exposed, v6 12).
- Finding: snipe chances barely exist. With CUT_FILTER only 4 of 1500 turns had any opponent-triangle cut option (our
  usable triangle must touch an opponent-owned triangle). REMOVE_PATH per game: v6 0.12-0.23, W_CUT=40 0.18,
  W_CUT=60+CUT_KILL 0.25, CUT_FILTER variants ~0. W_CUTPOT 1-2 does not create chances, 5 ruins play (1/10).
  Iters mode (no speed effect): all variants 22-30/60 vs v6, i.e. no strategic gain.
- Side finding (time mode, SPEEDUP 7, CPU clock): v6 wastes Gold search time on slow-engine path options.
  CUT_FILTER=1 112-75-13 (seed 101); CUT_FILTER=1 PATH_OPTS=0 127-73 vs v6 (seed 301), 124-76 vs CUT_FILTER=1;
  + W_CUT=40 CUT_KILL=1 71-48 (seed 701). Stats (60 games, seed 501, nopath vs v6): units/houses t5 6.7/7.6 vs 6.6/7.5,
  t10 19.9/14.1 vs 19.1/13.9, t15 26.8/14.8 vs 26.3/15.1, spawns/turn t6-13 2.44 vs 2.31, units per occupied house t10
  1.45 vs 1.42.
- Arena: `v6-cut-nopath` (B9_CUT_FILTER=1 B9_PATH_OPTS=0), `v6-cut-snipe` (+ B9_W_CUT=40 B9_CUT_KILL=1).

## opening2 (2026-11-05): mirror-aware opening, re-plan, center race — rejected (no gain)
Work copy: opening2 (defaults = v6 byte-identical by `--trace`; batch.cpp has GSTATS=1 like opening).
Params in `bots/v6.cpp`: `OPEN_OPP=1` (rollout opponent plays the mirror i^1 of our line: symmetric self-play),
`OPEN_OPPM` (bot9 OPP_MODEL inside rollouts), `OPEN_FOLLOW=1` (keep following at contact while enemy units within
GUARD+1 match the plan), `OPEN_WC`/`OPEN_CD` (objective bonus per held house whose mirror is <= CD steps),
`OPEN_RP*` (after the plan ends, re-plan each turn up to RP_T with RP_K-turn rollouts, opponent = growth planner from
its side, RP_MS online; best rollout's first line replaces the search). OPEN_DEBUG prints OPENEND/OPENOPP/OPENRP.
All vs baseline `v6:B9_W_STACK=-1,OPEN=1,B9_PATHS=0`, time mode SPEEDUP 7, 100 games each:
- OPEN_OPP=1: 54-46 (s61), 40-58 (s11), 44-56 (s41) = 46%. +OPPM=1 47-53, +WC=0.5 50-50, +K=10 worse growth.
  OPEN_WC=0.5 alone 48-52. OPEN_OPP=1,FOLLOW=1 37-63 (plan followed to t6.8 vs 6.3, but play after contact worse).
- OPEN_RP=1 (K3, 14 ms, 150 evals: only ~2 rollouts fit, ~3 ms local) 45-55; K2/10 ms/100 evals 41-59.
- Growth (s61, variant vs baseline): units t5 7.3/7.3, t8 15.0/15.2, t10 19.3/19.9, t15 25.1/26.4; spawns by t15 24.9/26.3.
  Every variant grows 0.5-1.5 units less by t10-15. Plan ends at turn 6.26 on average (contact).
- Opponent check: the baseline opponent matched our mirror prediction exactly until turn 5 (median; 3: 17%, 4: 18%,
  5: 31%, 6: 20%, 7+: 12%), i.e. the first 4 turns are nearly forced; the idle-opponent plan is already right there.
No arena strategy added.

## hunt (2026-11-05): finish when ahead, protect when behind (phase-dependent eval weights)
- Changes (the hunt copy, defaults = v6 byte-identical by `--trace`, FASTCHECK=1 0 mismatches): `tools/gen/bot9_post.py`
  `hTerm()` shared by `evaluate`/`fEvaluate`, phase set at turn start from units/triangles; `bots/v6.cpp` params
  `B9_H_LEAD` (ahead: units >= LEAD x theirs, +`B9_H_LEADMIN` (4), tris >= theirs), `B9_H_KILL`/`B9_H_DENY`/`B9_H_TRI`
  (ahead: extra per enemy unit / enemy tri / own tri), `B9_H_BEHIND` + `B9_H_BTHREAT` (threat x) + `B9_H_BSTACK`,
  `B9_H_WIN` (won state: 80% or opponent without units+tris; minus for lost). `batch/batch.cpp`: TSV columns
  lead_a/lead_b (first turn >= 5 with units >= 1.15x, +2, tris >=).
- Baseline self-play (time mode, SPEEDUP 7): game ends: 57% "can't score", 33% eliminated, 9% dominated, 6% 200 turns;
  median 40 turns. Leads (1.15x) are lost in only ~6% of games, so lead-to-loss is not a real leak vs our own bot.
- vs baseline (time mode, 80-160 games each): LEAD 1.3 KILL 10 WIN 200 33-41; KILL 4 DENY 4 TRI 2 50-48; WIN 200 alone
  34-40; BEHIND 1.3 BTHREAT 2 BSTACK -2 36-38; BTHREAT 1.5 49-49; LEAD 1.5 KILL 8 DENY 8 TRI 3 WIN 300 55-43;
  + BEHIND 1.3 BTHREAT 1.5: 56-42, 83-75 = 139-117 (54%, n.s.), turns from first lead to win 23.4 vs 25-31 for the
  baseline; lead-to-loss unchanged (9/92 vs 4/79).
- Arena: `v6-hunt-finish` (baseline + LEAD 1.5 KILL 8 DENY 8 TRI 3 WIN 300 BEHIND 1.3 BTHREAT 1.5).

## rotation (2026-11-05): two-field rotation as a plan constraint — rejected
- Top-game check (`learn/cluster.cpp`, 48 games of rank <= 50 players, 146 turns with >= 5 spawns): 96% of a
  burst's triangles were captured in the same turn, but only 26% of bursts are one connected cluster (mean 2.1 clusters,
  largest holds 72%). They do NOT empty the cluster: all its corners empty within 6 turns in 4% of bursts; 41-59% of
  corners empty at +1..+3. Per triangle: reset after 2.0 turns (60%), recapture after 3.3 turns (49%), half of the
  recaptures with an empty ring-owned corner (17% of corners of owned triangles are empty). Rule check: a triangle can
  have at most one empty owned corner (its corners are neighbours), so the minimum cycle is capture t, spawn t+1,
  vacate t+2, recapture t+3; top players are near it per triangle, not per field.
- Changes (the rotation copy, defaults byte-identical to v6 by `--trace`): `tools/gen/bot9_groups.py` (ROT_SNIP) + `bots/v6.cpp`
  params `B9_ROT` (bit 1: units on corners of our used triangles may only step toward a house outside them, bit 2: also
  triangles we can spawn now, bit 4: no unit enters them; the search picks among the allowed options), `B9_ROT_SAFE`,
  `B9_ROT_FROM/TO`, `B9_ROT_LA` (keep the constraint only if it wins a LA-turn engine rollout, growth planner both sides),
  `B9_ROT_MUT`, `B9_ROT_LA_MARGIN`. `batch/batch.cpp` GSTATS=1 (units/tris/houses/spawns/turns with >= 4 spawns at t5-20),
  `learn/gstat.py`.
- Results vs `v6:B9_W_STACK=-1,OPEN=1,B9_PATHS=0`: forced (iters 100) ROT=1 13-24, 3 11-27, 5 9-29, 7 5-32 (units t15
  25.4 -> 19.7-21.9, held houses 16 -> 12). Gated iters: ROT=1 LA=2 19-19, LA=3 15-23, ROT=3 LA=3 20-18. Time mode
  (SPEEDUP 7): ROT=1 LA=2 MUT=100 25-25 + 25-35, ROT=3 LA=3 13-37, ROT=1 LA=2 MARGIN=6 28-32. Units t15 26.2-27.2 (base)
  vs 23.9-26.5, turns with >= 4 spawns by t15 2.0-2.5 vs 1.9-2.4. Vacating costs held houses faster than it frees
  captures. No arena strategy added.

## imitate (2026-11-05): fit eval weights to top players' moves — no bot change
- Data (`learn/im/`): `prep.py` turns 63 games of rank <= 50 players (35 Gold, 26 Silver, from the top-game fetcher)
  into text; `imitate.cpp` replays every usable turn, simulates v6's move (`B9_W_STACK=-1,OPEN=1,B9_PATHS=0`, iters 100)
  and the player's actual move against the opponent's recorded move, and writes the bot9 eval features of both
  resulting states (`samples.tsv`, 1,083 turns, 83 with the same move). `fit.py`: pairwise ranking fit, want
  w . (f_top - f_ours) > 0, 678 train / 322 validation turns.
- Agreement with the top player's choice (of decided turns): v6 weights (W_TRI 10) 40.5%, arena #1 weights (TRI 14,
  UNIT 16) 42.7%; i.e. our eval prefers our own move in most turns. Refit on the 10 core terms: 74-76% on validation
  (house weight goes to -12..-14, nblocked to -10..-11, nthreat to -6); with the extra features (unit/house counts per
  side, contact, stacks, ...) 80%.
- Feature means (top - ours): held houses -1.8 (-3.1 after turn 15), occupied houses -0.9, max stack +0.4,
  contact +0.9 (+3.0 after turn 15): top players hold fewer houses with bigger stacks and stay in contact.
- No arena strategy added; no batch result for a fitted weight set is recorded.
