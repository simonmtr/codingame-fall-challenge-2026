// bot8: bot7 (kill moves) with defence: stacks the opponent can surround next turn are penalised, and the search tries
// escape and reinforcement group moves for them; units are worth less over the last 30 turns (ENDGAME). (EXPAND, the early expansion phase, lost 2-10% locally: off.)
#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
#include "bot5.cpp"
