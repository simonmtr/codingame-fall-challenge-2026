# Bot versions

Every earlier bot and every file submitted to CodinGame, kept so ladder results and local ratings stay reproducible.
Ladder ranks: [`../docs/RESULTS.md`](../docs/RESULTS.md); features per file: [`../docs/FEATURES.md`](../docs/FEATURES.md).

## Development versions (multi-file; build a single file with `tools/inline.py <file> submit.cpp`)

| File | Note |
|---|---|
| `bot.cpp` | v1: greedy triangle capturer. |
| `bot2.cpp` | v2: hill climbing over one-turn action sets, scored with the engine (`build_bot2.sh` builds it). |
| `bot3.cpp` | Bronze boss logic ported to C++, tuned attacks, SAFE re-routing; base of every later bot. |
| `bot3_backup_safe.cpp` | Byte-identical copy of `candidate_safe.cpp`. |
| `candidate_safe.cpp` | bot3 + SAFE as submitted (41627136). |
| `submissions_v1_attack.cpp` | bot3 with up to 3 attacks per turn, as submitted (41626970). |
| `bot4.cpp` | bot3 plan + one-turn engine search. |
| `bot5.cpp` | bot4 + fast turn simulation + iterated local search. |
| `bot6.cpp` | bot5 + formation movement (worse). |
| `bot7.cpp` | bot5 + kill moves. |
| `bot8.cpp` | bot7 + defence moves + endgame unit weights. |
| `bot9.cpp` | bot8 + growth (spawn toward the next capture, several captures planned at once). |
| `bot10.cpp` | bot9 + target-state planner; weaker locally, never submitted. |
| `bot_v2.cpp` | New line: 3-turn tree over whole-army plans from 5 generators. |
| `bot_v2_bossplan.cpp` | + bot9's plan as a sixth plan in the tree. |
| `bot_v2_bossplan_refine.cpp` | + unit-by-unit refinement of the chosen plan. |
| `bot_v2_bossplan_refine_macros.cpp` | + triangle actions, kill and defence group moves, random kicks in the refinement. |
| `build_bot2.sh` | Historical build script of bot2 (inlines `sim/engine.h`). |

## Submitted files (exact single-file code sent to CodinGame)

| File | Note |
|---|---|
| `submitted_41627921_bot4.cpp` | bot4, Silver 209/519. |
| `submitted_41628214_bot5.cpp` | bot5, Silver 214/530. |
| `submitted_41628406_bot6.cpp` | bot6, replaced at 56% (Silver 244). |
| `submitted_41628455_bot7.cpp` | bot7, Silver 229/538. |
| `submitted_41628562_bot8.cpp` | bot8, Silver 232/539. |
| `submitted_41628714_bot9.cpp` | bot9, Silver 226/542. |
| `submitted_41628885_bot_v2_bossplan_refine_macros.cpp` | bot_v2 line, Silver 256/650; the arena's `ref-ladder` yardstick. |
| `submitted_41637151_ref-ladder.cpp` | The same bot resubmitted from the arena (only the parameter header differs). |
| `submitted_41637473_v4r.cpp` | v4r: growth loop + v3 search. |
| `submitted_41637745_v4r-blocked8.cpp` | v4r with the cycle-aware evaluation (`B9_W_BLOCKED=8`). |
| `submitted_41637835_v4r-blocked8.cpp` | Same parameters, with a 28 ms search budget (`B9_BUDGET_MS`); `bots/frozen/live-41637835.cpp` is an identical copy. |
| `submitted_41637836_v4r-blocked8-mixtop.cpp` | + opponent model mix (`B9_OPP_MIX=5`), Silver 265/651. |
| `submitted_41638141_v4r-blocked8-mixtop.cpp` | The same strategy after the speed work; scored 0.0 on the ladder (cause not recorded). |
| `submitted_41644949_v6-stack1.cpp` | v6 (Gold) with a stacking bonus, Gold 202/407. |
| `submitted_41645287_v6-stack1-open-nopath.cpp` | + turn-1 opening plan, no path actions in the search. |
| `submitted_41645398_v6-open-nopath-tri14-unit16.cpp` | Final bot: + triangle weight 14, unit weight 16 (`make bot` builds this file). |
