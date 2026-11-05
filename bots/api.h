#pragma once
// Interface between a bot and the two ways it runs:
// - online: a normal program on stdin/stdout (CodinGame, the arena, sim/sim). Search budget = wall time.
// - plugin: a shared library the arena loads (PLUGIN defined); same budget rules as batch.
// - batch:  compiled into batch/batch.cpp with BATCH defined; many games run in threads of one process, no I/O,
//           search budget = a fixed number of iterations (ITERS), so every game is reproducible from its seed.
// A bot is a class derived from BotBase, with all its state in members (no globals: games run in parallel), its
// parameters read through a ParamGet (environment online, a parameter map in batch), and one BOT_MAIN line.
#include "../sim/engine.h"
#include <climits>
#include <functional>
#include <iostream>
#include <memory>

using ParamGet = function<const char *(const char *)>;  // parameter value by name, nullptr: use the default

struct BotBase {
    virtual ~BotBase() {}
    // reads one turn of referee input (the first call also reads the initial input) and returns the command line;
    // "" at the end of the input
    virtual string turn(istream &in) = 0;
};

// per-turn search budget: wall time online, a fixed number of iterations when iters > 0
struct Budget {
    double ms = 0;
    long iters = 0, used = 0;
    chrono::steady_clock::time_point t0;
    void start(double ms_, long iters_) { ms = ms_; iters = iters_; used = 0; t0 = chrono::steady_clock::now(); }
    bool more() {
        if (iters > 0) return used++ < iters;
        used++;
        return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() < ms;
    }
};

// one turn of referee input into an engine Game, player 0 = us; returns false at the end of the input
inline bool readTurn(istream &in, Game &g, bool first) {
    if (first) {
        int n;
        if (!(in >> n)) return false;
        g.n = n;
        for (int i = 0; i < n; i++) { int id, x, y; in >> id >> x >> y; g.X[id] = x; g.Y[id] = y; }
    }
    int sp, so;
    if (!(in >> sp >> so)) return false;
    g.score[0] = sp; g.score[1] = so;
    for (int i = 0; i < g.n; i++) { int id, a, b; in >> id >> a >> b; g.units[0][id] = a; g.units[1][id] = b; }
    for (int i = 0; i < g.n; i++) g.nb[i].clear();
    int pc; in >> pc;
    for (int i = 0; i < pc; i++) { int a, b; in >> a >> b; g.addEdge(a, b); }
    int tc; in >> tc;
    g.tri.assign(tc, Tri());
    for (auto &t : g.tri) {
        int ow, mc, oc;
        in >> t.a >> t.b >> t.c >> ow >> mc >> oc;
        t.owner = ow; t.initialOwner = ow; t.can[0] = mc; t.can[1] = oc;
    }
    int lc; in >> lc;
    for (int i = 0; i < lc; i++) { int a, b; in >> a >> b; }
    memcpy(g.rem, g.units, sizeof g.units);
    g.killedSurrounded = false;
    return true;
}

// registry of the bots compiled into the batch engine
using BotFactory = function<unique_ptr<BotBase>(const ParamGet &)>;
struct BotInfo { BotFactory make; string params; };  // params: the bot's parameter list "NAME=default ..."
inline map<string, BotInfo> &botRegistry() { static map<string, BotInfo> r; return r; }
struct BotReg { BotReg(const char *name, BotFactory f, const char *params) { botRegistry()[name] = {f, params}; } };

#define BOT_CAT2(a, b) a##b
#define BOT_CAT(a, b) BOT_CAT2(a, b)
// BOT_MAIN("name", Class, "NAME=default ..."): registers the bot in the batch engine, or is the program's main online
#ifdef BATCH
#define BOT_MAIN(name, cls, params) \
    static BotReg BOT_CAT(botReg_, __COUNTER__)(name, [](const ParamGet &get) { return unique_ptr<BotBase>(new cls(get)); }, params);
#elif defined(PLUGIN)  // shared library the arena loads at run time (hot reload on source change)
#define BOT_MAIN(name, cls, params) \
    extern "C" BotBase *arena_make_bot(const ParamGet *get) { return new cls(*get); } \
    extern "C" const char *arena_bot_params() { return params; }
#else
#define BOT_MAIN(name, cls, params)                                                   \
    int main() {                                                                      \
        ios::sync_with_stdio(false);                                                  \
        cls bot([](const char *k) { return (const char *)getenv(k); });               \
        while (true) {                                                                \
            string s = bot.turn(cin);                                                 \
            if (s.empty()) return 0;                                                  \
            cout << s << endl;                                                        \
        }                                                                             \
    }
#endif
