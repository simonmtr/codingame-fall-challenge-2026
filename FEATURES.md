# Bots and features

New bots start from `bot_v2.cpp`. Every following bot is named after the feature it adds:
`bot_v2_<feature>.cpp`, then `bot_v2_<feature>_<feature>.cpp`, and so on, so the file name says what it contains.
This table maps every bot file to its features; add a row for each new bot.

| File | Based on | Features |
|---|---|---|
| `bot_v2.cpp` | written from scratch (rules engine knowledge only) | whole-army plans from 5 generators (capture with spawning, capture without spawning, kill a stack, defend threatened stacks, advance); 3-turn move tree with the opponent playing capture-with-spawning; position evaluation at the leaves; all magic numbers in one parameter table, overridable by environment variables |
| `bot_v2_bossplan.cpp` | `bot_v2.cpp` | + bot9's base plan (bot3 with goals and growth) as a 6th plan in the tree (root and next turn), opponent's first turn predicted with the same logic |
| `bot_v2_bossplan_refine.cpp` | `bot_v2_bossplan.cpp` | + unit-by-unit refinement of the chosen plan (each unit's step scored by simulating the turn); tree gets `TREE_SHARE` of the turn budget |
| `bot_v2_bossplan_refine_macros.cpp` | `bot_v2_bossplan_refine.cpp` | + refinement varies triangle actions (spawn corner, attack, nothing), tries kill and defence group moves, spends the rest of the turn on random kicks |

## Earlier bots (based on the Bronze boss logic)

| File | Features |
|---|---|
| `bot3.cpp` | Bronze boss logic (`referee/config/level3/Boss.cs`) ported to C++; tuned attacks; SAFE re-routing; options GOALS, ZONES, GROWTH, TARGET |
| `bot4.cpp` | bot3 plan + one-turn engine search against a bot3 opponent prediction |
| `bot5.cpp` | bot4 + fast turn simulation + iterated local search; options KILLS, DEFENCE, ENDGAME, EXPAND |
| `bot6.cpp` | bot5 + formation movement (bot3 GOALS=2) |
| `bot7.cpp` | bot5 + kill moves |
| `bot8.cpp` | bot7 + defence moves + endgame unit weights |
| `bot9.cpp` | bot8 + growth (spawn toward next capture, several complete captures) |
| `bot10.cpp` | bot9 + target-state planner (bot3 TARGET); not submitted, weaker locally |

Ladder results of every submission: `RESULTS.md`.
