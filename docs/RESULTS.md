# Results

Ladder results of every submission, and the tests behind them. Update after each submission reaches 100% of its ranking games.

## Submissions

Rank and score are read at 100% of the ranking games; later ranks drift as other players resubmit.

| Submission | Date (UTC) | Bot | Code | Final league rank | Score | Battles won |
|---|---|---|---|---|---|---|
| 41626742 | 2026-11-03 | bot3: Bronze boss logic, attacks only above 40 units at 8+ enemies | not saved | Bronze: promoted to Silver; Silver 270/487 | | Bronze: 70/100 |
| 41626970 | 2026-11-03 | bot3: up to 3 attacks per turn at 5+ enemies, no `ADD_PATH` | `versions/submissions_v1_attack.cpp` | Silver 264/492 | | |
| 41627136 | 2026-11-03 | bot3 + SAFE (re-route units about to be surrounded) | `versions/candidate_safe.cpp` | Silver 275/509 | 20.39 | |
| 41627921 | 2026-11-03 | bot4: bot3 plan + engine search (MARGIN=2), goal-driven idle units, O3 pragma | `versions/submitted_41627921_bot4.cpp` | Silver 209/519 | 26.00 | 37/63 (59%) |
| 41628214 | 2026-11-03 | bot5: bot4 + fast turn simulation (6x) + iterated local search (18x evaluations) | `versions/submitted_41628214_bot5.cpp` | Silver 214/530 | 26.51 | 36/67 (54%) |
| 41628406 | 2026-11-03 | bot6: bot5 + formation movement (hold houses with few units) | `versions/submitted_41628406_bot6.cpp` | replaced at 56%: Silver 244/535 | 24.15 | 23/35 (66%) |
| 41628455 | 2026-11-03 | bot7: bot5 + kill moves (group moves that surround enemy stacks) | `versions/submitted_41628455_bot7.cpp` | Silver 229/538 | 25.78 | 41/67 (61%) |
| 41628562 | 2026-11-03 | bot8: bot7 + defence (threat penalty, escape and reinforcement moves) + endgame unit weights | `versions/submitted_41628562_bot8.cpp` | Silver 232/539 | 26.00 | 36/68 (53%) |
| 41628714 | 2026-11-03 | bot9: bot8 + growth (spawn toward the next capture, several complete captures planned at once) | `versions/submitted_41628714_bot9.cpp` | Silver 226/542 | 26.61 | 40/68 (59%) |
| 41628885 | 2026-11-03 | bot_v2_bossplan_refine_macros: 3-turn tree over whole-army plans (incl. bot9 base plan), plan refined unit by unit with triangle actions, kill/defence group moves and kicks | `versions/submitted_41628885_bot_v2_bossplan_refine_macros.cpp` | Silver 256/650 | 27.17 | 114/260 (44%) |
| 41637151 | 2026-11-04 | ref-ladder: arena strategy (submitted_41628885_bot_v2_bossplan_refine_macros.cpp) | `versions/submitted_41637151_ref-ladder.cpp` | ranking | | |
| 41637473 | 2026-11-04 | v4r: arena strategy (bots/v4r.cpp) | `versions/submitted_41637473_v4r.cpp` | ranking | | |
| 41637745 | 2026-11-04 | v4r-blocked8: arena strategy (bots/v4r.cpp, B9_W_BLOCKED=8) | `versions/submitted_41637745_v4r-blocked8.cpp` | ranking | | |
| 41637835 | 2026-11-04 | v4r-blocked8: arena strategy (bots/v4r.cpp, B9_W_BLOCKED=8) | `versions/submitted_41637835_v4r-blocked8.cpp` | ranking | | |
| 41637836 | 2026-11-04 | v4r-blocked8-mixtop: arena strategy (bots/v4r.cpp, B9_OPP_MIX=5 B9_W_BLOCKED=8) | `versions/submitted_41637836_v4r-blocked8-mixtop.cpp` | ranking | | |
| 41638141 | 2026-11-04 | v4r-blocked8-mixtop: arena strategy (bots/v4r.cpp, B9_OPP_MIX=5 B9_W_BLOCKED=8) | `versions/submitted_41638141_v4r-blocked8-mixtop.cpp` | ranking | | |
| 41644949 | 2026-11-05 | v6-stack1: arena strategy (bots/v6.cpp, B9_W_STACK=-1) | `versions/submitted_41644949_v6-stack1.cpp` | ranking | | |
| 41645287 | 2026-11-05 | v6-stack1-open-nopath: arena strategy (bots/v6.cpp, B9_PATHS=0 B9_W_STACK=-1 OPEN=1) | `versions/submitted_41645287_v6-stack1-open-nopath.cpp` | ranking | | |
| 41645398 | 2026-11-05 | v6-open-nopath-tri14-unit16: arena strategy (bots/frozen/v6-r1.cpp, B9_PATHS=0 B9_W_STACK=-1 B9_W_TRI=14 B9_W_UNIT=16 OPEN=1) | `versions/submitted_41645398_v6-open-nopath-tri14-unit16.cpp` | ranking | | |

## Online tests

| Test | Result |
|---|---|
| bot3 vs bot4 (older build: no O3, no goals), paired games on the same map, 37 Silver players ranked 100-337 (`battles/ab40.tsv`) | bot4 won 20, bot3 13; only bot4 won 8, only bot3 won 1; sign test p = 0.039 |
| bot3 without and with SAFE, 8 players ranked 150-227 | 1 vs 2 wins; units lost to surrounds 201 vs 108 |
| bot3 vs bot4, 8 + 7 players | 2 vs 4 wins (inconclusive) |
| Turn time online vs local (same game) | local -O2 2.0 ms; online O3 14.5 ms; online without pragma 27.2 ms |

## Simulator checks and tests

The simulator reproduces online games exactly: 19 replayed games (16 against ladder players with their recorded moves, 3 between our own versions) matched on every turn and in the final score (`tools/replay_check.sh`). Its opponents are all bot3-family bots, so its win rates overstate gains against the ladder.

| Change | Win rate (games) |
|---|---|
| SAFE vs previous bot3 | 57% ± 5 (400) |
| Idle units stay instead of wandering (`WANDER=0`) | 2% (200), rejected |
| Keep 1 / 2 / 4 triangles unspent (`SPAWN_MIN_TRIS`) | 20% / 4% / 2% (200), rejected |
| Goal-driven idle units (`GOALS=1`, `GOAL_STRICT=0`) vs bot3 | 63% ± 5 (400) |
| Goals with strict acceptance (`GOAL_STRICT=1`) vs bot3 | 44% (200), rejected |
| bot6 (formation) vs bot5 | 36% ± 13 (50) |
| bot7 (kill moves) vs bot5 | 78% ± 13 (40) |
| bot8 (defence, before endgame weights) vs bot7 / bot5 | 45% ± 15 / 70% ± 14 (40) |
| bot9 (bot8 + computed safe zones, guards, early home attacks) vs pool of top-3 bots (plain and jittered) | 58% ± 7 (200); bot8 74% ± 6 |
| bot9 without guards (`ZONE_GUARDS=0`) / with lighter guards (largest stack only) | 72% / 58% (200): guards cost growth |
| Growth (bot9 as submitted: both options) / spawn corner only / multi-capture only, vs pool | 75% / 70% / 76% (200); bot8 74% |
| bot_v2 (tree over 5 own plans) vs bot9 | 0/4 games: own plans grow too slowly (9 units at turn 15 vs 18) |
| bot_v2_bossplan (+ bot9 base plan as 6th plan) vs bot9 | 5% ± 7 (40); bot9 plan alone vs bot3 48% (integration check) |
| bot_v2_bossplan_refine (+ unit-by-unit refinement) vs pool | 51% (tree share 0.5), 66% (0.3), 55-61% (other share/depth); extra rollout turns 22-30% |
| bot_v2_bossplan_refine_macros vs pool | 76% ± 8 (100); bot9 75% |
| Note | local win rates are against our own bot3-style bots and have not predicted ladder ranks (bot7/bot8 74% locally, ranked 229/232); decide with ladder and online paired games |
| Early expansion phase (`EXPAND`, houses and corners weigh more for 25-60 turns) vs bot8 | 2-10% (40 per variant), rejected: units stopped growing |
| bot4 vs bot3, online-equivalent search budget | 97% ± 2 (200) |

## To do

- Resubmit bot6 (`submitted_41628406_bot6.cpp`) at a quiet moment and let it reach 100%, to get its final rank: it was replaced at 56% (rank 244, 23/35 battles won).
