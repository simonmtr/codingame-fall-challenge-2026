# Backlog

## Optimization engine (B)

- Fitness of a parameter set: win rate in the parallel simulator (`sim/gauntlet.sh`), 100-200 games against an opponent pool.
- Optimizer: CMA-ES or a simple genetic algorithm over the magic numbers of the current bot (the parameter table at the top
  of the bot file, each overridable by an environment variable of the same name). About 16 candidates per generation.
- Self-play league: every few generations the current champion joins the opponent pool; the pool starts with our best
  ladder bots (`tools/build_top.py`), plain and jittered.
- Cost: 200 games take about 18 s, so a generation of 16 about 5 min and 40 generations about 3-4 h; can run unattended.
- Submit the champion every few hours; the ladder decides.

## Limits to keep in mind (C)

- The optimizer only tunes weights: a feature the evaluation does not have cannot be found by tuning.
- Self-play can overfit to its own style: the league with old versions, jittered opponents and the ladder dampen it.
- Gold opens 2026-11-05 09:00 UTC (paths: `ADD_PATH`/`REMOVE_PATH`); the contest ends 2026-11-09 09:00 UTC. The bot
  for the Gold opening should be submitted a few hours before so it is at 100% when the Silver boss is picked.

## Known issues

- Replay fidelity: 187 of 188 saved online games replay to their exact online final score. `battles/g916218598.log`
  differs at the end of the game (online 651 and elimination "can't score"/"no units" timing differs; local 661).
- To do from `RESULTS.md`: resubmit bot6 (`submitted_41628406_bot6.cpp`) to get its final rank.
