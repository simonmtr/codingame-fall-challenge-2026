// rnd: random bot for smoke tests of the engines: each stack moves to a random neighbour or stays, each usable
// triangle spawns on a random corner.
#include "api.h"

namespace rnd {
struct Bot : BotBase {
    Game g;
    bool first = true;
    mt19937 rng;
    Bot(const ParamGet &get) { const char *s = get("SEED"); rng.seed(s ? atoi(s) : 1); }
    string turn(istream &in) override {
        if (!readTurn(in, g, first)) return "";
        first = false;
        string out;
        auto add = [&](const string &c) { if (!out.empty()) out += ';'; out += c; };
        for (auto &t : g.tri)
            if (t.owner == 0 && t.initialOwner == 0) {
                int c[3] = {t.a, t.b, t.c}, k = rng() % 3;
                add("SPAWN " + to_string(c[k]) + " " + to_string(c[(k + 1) % 3]) + " " + to_string(c[(k + 2) % 3]));
            }
        for (int v = 0; v < g.n; v++)
            if (g.units[0][v] > 0 && !g.nb[v].empty() && rng() % 2)
                add("MOVE " + to_string(v) + " " + to_string(g.nb[v][rng() % g.nb[v].size()]) + " " + to_string(g.units[0][v]));
        return out.empty() ? "WAIT" : out;
    }
};
}  // namespace rnd

BOT_MAIN("rnd", rnd::Bot, "SEED=1")
