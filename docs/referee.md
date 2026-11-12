# `referee/`: the game's official referee

`referee/` is a git submodule pointing at [eulerscheZahl/TryAngle-Catch](https://github.com/eulerscheZahl/TryAngle-Catch),
the public source of the game's referee (Java, built with Maven), at the commit cloned during the contest. It is linked,
not copied, because that repository has no license.

What it was used for:

- `sim/engine.h` is a C++ port of its game logic. The port was checked by replaying downloaded online games: 187 of
  188 reach the exact online final score.
- The Bronze boss (`config/level3/Boss.cs`) is the starting point of `bot3`, and so of the growth loop in the final
  bot (`bots/growth.h`).
- `config/` holds the league statements and boss bots.

Nothing in this repository needs it to build or run: the bot, the simulator, the arena and the batch engine use only
`sim/engine.h`. To fetch it anyway: `git submodule update --init referee`.
