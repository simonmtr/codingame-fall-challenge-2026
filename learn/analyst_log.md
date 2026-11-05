# Analyst log

One entry per analyst run (brief: learn/ANALYST.md).

## 2026-11-05 setup
- Last game id analysed: 917127973 (all games up to the LEARNINGS.md section 6 scan).

## 2026-11-05 ~19:00 UTC run 1
- Last game id analysed: 917130724 (index rows after 917127973: 42 games, 9 vs rank <= 50: player82 4, player10 5,
  player53 6, player8 7, player11 8, player7 9, player51 10, player15 39, + 1).
- Findings (9 games vs rank <= 50, `learn/stat.sh`): top u5/u10/u15 10.1/25.9/42.2, houses t10 16.3, spawns per turn
  t6-13 3.44, stack t10 1.56; us 9.2/16.1/13.4, 8.8, 1.32, 1.62 (lost all 9; our stack is not thinner than theirs in
  these games, our spawn rate is the gap). Old sparring bot `top` vs v6 (LEAGUE=3, 40 games, seed 1): 0/40,
  u5/u10/u15 5.9/10.9/12.8, spawns 1.12, stack 1.12.
- Cause: the one-turn evaluation rated a spawn as a loss (triangle goes neutral, -W_TRI 10, vs +W_UNIT 6 for the unit),
  and W_STACK pushed singles.
- Step: `top` defaults W_UNIT 6 -> 14, W_STACK 1.5 -> 0 (bots/top.cpp, bots/topstyle.h Cfg). Result: 7/40 wins (seed 1),
  6+2 draws/40 (seed 101); u5/u10/u15 7.2/15.6/17.9, spawns 1.53, stack 1.29. W_UNIT 20 = same as 14 (spawn count is
  limited by usable triangles, not the weight). Rejected: W_CORNER 3 (0/40, units sit on corners), W_CORNER 0.75/0
  (more units, 5/40), W_TRI 6 (0/40), W_BLOCKED 10 (5/40), W_HOUSE 3 (6/40), S_GSTART=0 (0/40).
- New tools: `learn/replay` accepts "SEED <s>" (batch map) as first line; `learn/topbatch.sh <seed> [spec]` (40 traced
  games top v6 + stats, ~4 s); `learn/stat.sh` (group means from replay outputs).
- Next idea: spawns are capped by usable triangles: make units leave corners right after a spawn (cycle 3-4 turns) and
  expand to new triangles (top cycles 18-20 distinct triangles by t15); e.g. a per-triangle "turns since usable" term or
  a 2-unit move-out after spawn.

## 2026-11-05 ~19:15 UTC run 2
- Last game id analysed: 917133938 (63 new rows: 54 live battles of the current submission v6-stack1, 9 test games;
  top-50 opponents only in tests: player76 11, player40 12, player42 13, player77 19, all lost).
- Data caveat (new): game logs miss stdout on many turns (`""`, winners too), and every loser has score -1, so -1 is
  no timeout signal and replays desync after the first empty turn. New `learn/losses.py <after_id>` classifies losses
  using the replay only up to that turn (`ok`).
- Live: 39 wins, 15 losses. Loss causes (running count): out-grown 7, other 5, surrounded 2, log gap 1, timeout 0
  (not detectable), dominated 0. Most common: out-grown, e.g. 917125286 vs player3 (261): units t10 11-21, we stall t2-t5
  at 4 units with 0 triangles and move only 2-4 of our units per turn (they move all); 917125358 vs player64 (274):
  t10 11-17.
- Step: arena variant `v6-stack1-unit16` (B9_W_STACK=-1 B9_W_UNIT=16, values more units -> more spawns). Batch vs
  v6-stack1 (LEAGUE=3, iters 100): 24-16 (seed 7), 36-8-36 (seed 101), 44-6-30 (seed 201) = 104-14-82 of 200 (55%
  of decisive). vs top 32/40 (stack1: 33/40). Arena to judge.
- Next idea: early stall (turns 2-6, units idle, 0 triangles) in out-grown losses: check v6's early turns on those maps
  (`maps/` + `learn/timereplay`) for idle units; growth.h should move every free unit toward a new corner.

## 2026-11-05 ~19:15 UTC run 3
- Last game id analysed: 917136531 (file row 349; note: index rows are not in id order, `learn/losses.py` uses file
  order). New: 23 live battles of v6-stack1 (fetched 18:59-19:02), 28 test games.
- Live: 9 wins, 14 losses: out-grown 10, other 3, gap 1. Running count: out-grown 17, other 8, surrounded 2, gap 2,
  dominated 0, timeout 0 (not detectable). Most common: out-grown, usually even at t5 and behind by t10-t15, e.g.
  917132747 vs player25 (189): u5 6-5, u10 9-16; 917132504 vs player34 (194): u10 22-27, u15 26-49.
- Tests vs rank 12-23 (11 games: player87, player56, player44, player68, player5, player81, player51, player43,
  player39, player86, player27), all lost: top u5/u10 11.0/26.5, h10 15.8, spawns t6-13 3.16, stack t10 1.56; us
  9.8/19.7, 12.2, 1.65, 1.55 (u15 not valid: logs gap at t11-22). Same picture as runs 1-2. Pattern in 917135457
  (player51): they complete 5-7 triangles in one turn (t6, t9) and spawn them all next turn; we complete 1-3 per turn.
- Step: arena variant `v6-stack1-open-unit16` (B9_W_STACK=-1 OPEN=1 B9_W_UNIT=16). Batch vs v6-stack1-open (LEAGUE=3,
  iters 100): 24-16 (seed 301), 22-18 (seed 401) = 46-34. Rejected: OPEN + GROUPS=3 vs stack1-open 78-2-80 of 160
  (neutral in self-play). Arena now: opening-roll 1644, stack1-open 1621, groups3 1607, unit16 = stack1 (1558).
- Next idea: batch triangle completion: count triangles we complete per turn vs top (they burst 5-7 on one turn);
  a term that rewards several corners closing in the same turn (synchronised moves) instead of one at a time.

## 2026-11-05 ~19:25 UTC run 4
- Last game id analysed: 917141363 (file row 368; 19 new rows: 1 live battle, 18 tests). Current submission:
  v6-stack1-open-nopath (41645287), ladder rank 266/843 (14% done).
- Live: 0 wins, 1 loss: out-grown, 917137098 vs player28 (191): u5 13-15, u10 20-22, u15 24-21 (lost t93).
  Running count: out-grown 18, other 8, surrounded 2, gap 2, dominated 0, timeout 0. Most common: out-grown.
- Tests vs rank 19-28 (player4, player19, player46, player53, player14, player52; 6, all lost) + the
  battle: top u5/u10/u15 10.9/25.4/37.9, h10 14.7, spawns t6-13 2.93, stack t10 1.69; us 9.7/19.9/20.9, 14.4, 1.77,
  1.56. New numbers: triangles held per turn t5-14 top 3.1 vs us 1.7 (max burst 15 vs 6 in 917140654 vs player14);
  houses per unit t5-14 top 0.65 vs us 0.78 (they hold fewer houses per unit); share of units moved per turn is the
  same (top 64%, us 68%), so they don't move more, they close more triangles with the moves they make.
- Step: arena variants on top of the best (open-nopath = B9_PATHS=0 B9_W_STACK=-1 OPEN=1):
  `v6-open-nopath-tri14` (+B9_W_TRI=14) vs base (LEAGUE=3, iters 100): 22-18 (seed 501), 58-2-40 (601), 57-1-42 (701)
  = 137-100 (58% decisive). `v6-open-nopath-tri14-unit16` (+B9_W_UNIT=16): 60-2-38 (601), 57-1-42 (701) = 117-80
  (59%). unit16 alone: 23-17 (501), 52-2-46 (601), neutral. Retired `v6-stack1-unit16` (arena 1518 vs nopath 1627).
- Next idea: if tri14 holds in the arena, try W_TRI 18/22 (higher value of held triangles) and check whether triangles
  held per turn rises toward 3 (measure with batch --trace + learn/replay, column t).
