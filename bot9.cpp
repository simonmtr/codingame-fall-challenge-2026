// bot9: bot8 with computed safe zones (bot3 ZONES): guards on contested corners of my triangles when they can be held,
// growth everywhere else, captures prefer safe triangles, and enemy stacks that threaten my triangles are attacked early.
#define BOT3_ZONES_DEFAULT 1
#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
#include "bot5.cpp"
