# Problem statement

The game is *TryAngle Catch*, the game of the **CodinGame Fall Challenge 2026**. The official statement is on the
contest page: <https://www.codingame.com/contests/fall-challenge-2026>. It is not copied into this repository.

Where the rules are described here:

- [README](../README.md), section "The game in four sentences": a short summary.
- [`sim/engine.h`](../sim/engine.h): the rules as implemented in the local engine, checked against online games.
- [`LEARNINGS.md`](LEARNINGS.md) §1: the rules that matter for play, as verified in the engine.
- [`referee/`](../referee) (git submodule, see [`referee.md`](referee.md)): the game's referee source, whose `config/`
  holds the league statements.
