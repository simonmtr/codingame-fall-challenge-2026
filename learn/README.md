# learn: what the data says (2026-11-04)

Tools: `topjson.py` (top game JSON to text), `events.cpp` (replays a game in sim/engine.h, prints spawns, attacks,
surround kills and per-turn stats; `SHOW=<turn> SHOWN=<n>` dumps the board), `agg.py` (stats over topgames/games, written locally by `tools/top_games.py`),
`agg2.py` + `simtrace.sh` (same for local sim games), `w/*.sh` (bot wrappers with parameters for sim/sim).
Journal: `journal.jsonl`.

## Findings
1. Top players win on economy, then by surrounding: first spawn turn ~2 (us ~5), 3-4 spawns per turn by turns 6-15
   (us ~1), each triangle reused every ~5 turns (us ~9), 27 units and 5 triangles at turn 10 (us 17 and 1). About 1.3
   units per occupied house; kills come from surrounding (12-16 per game), attacks are rare. Games end by elimination
   around turn 20-40.
2. v3's 15 newer flags hurt: v3 with them off wins 364/400 against full v3.
3. v3's base plan freezes: owned corners of one-missing triangles were all held, so no unit was free (WAIT forever).
   Fixed in v4 by S_PLAN2.
4. The ladder bot's growth loop (bots/growth.h) is a far better base plan than v3's; with v3's search on top, rollouts of
   v3 base plans (ROLLOUT=2) ruin it, ROLLOUT=0 is essential.
5. The rest of the gap to ref-ladder is in the search: bot9 (growth + bot5 search with kill/defence group moves) scores
   ~47% vs ref-ladder; v4 (growth + v3 search) ~18%.

## Best v4 (defaults of bots/v4.cpp)
S_REFGROWTH=1 S_OPP_GROWTH=1 ROLLOUT=0 W_UNIT=12 W_EXPOSE=10, v3 extras off, S_THREAT=0.
vs v3: 180-20 of 200 (batch). vs ref-ladder: 29 wins of 160 (sim, two seed sets).
Next: port bot5's KILLS/DEFENCE group moves into v4's mutate, or put v3's flags on top of bot9's search.
