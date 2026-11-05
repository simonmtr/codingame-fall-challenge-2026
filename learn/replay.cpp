// Replays a top game (text from topjson.py) in the engine, prints per-turn stats for both players.
// Usage: replay < game.txt   (line1 nodes, line2 edges, line3 units, then "cmd0\tcmd1" per turn)
//        or line1 "SEED <s>" (map of batch/batch --seed s, i.e. game index 2*(s-seed0)), then "cmd0\tcmd1" per turn
#include "../sim/engine.h"
#include <iostream>
int main(int argc, char **argv) {
    bool verbose = argc > 1;
    string nodes, edges, us; getline(cin, nodes);
    Game g; g.league = 2;
    if (nodes.rfind("SEED ", 0) == 0) { g.league = LEAGUE; mt19937_64 rng(strtoull(nodes.c_str() + 5, nullptr, 10)); g.generate(rng); }
    else { getline(cin, edges); getline(cin, us); g.load(nodes, edges, us); }
    string line; int turn = 0;
    printf("n=%d tris=%zu\n", g.n, g.tri.size());
    printf("turn | u0 t0 h0 sp0 at0 mv0 stk0 | u1 t1 h1 sp1 at1 mv1 stk1 | score\n");
    while (getline(cin, line)) {
        turn++;
        while (g.finalizeTurn()) {}
        size_t tab = line.find('\t');
        string c[2] = {line.substr(0, tab), tab == string::npos ? "" : line.substr(tab + 1)};
        vector<Game::Task> ts; string err;
        int cnt[2][5] = {};
        for (int p = 0; p < 2; p++) { vector<Game::Task> t; g.parse(p, c[p], t, err); for (auto &x : t) { cnt[p][x.type]++; ts.push_back(x);} }
        g.runTasks(ts);
        while (g.finalizeTurn()) {}
        int h[2] = {}, occ[2] = {}, mx[2] = {};
        for (int v = 0; v < g.n; v++) { int o = g.nodeOwner(v); if (o >= 0) h[o]++; for (int p = 0; p < 2; p++) if (g.units[p][v]) { occ[p]++; mx[p] = max(mx[p], g.units[p][v]); } }
        printf("%3d | %2d %2d %2d %d %d %2d %.1f/%d | %2d %2d %2d %d %d %2d %.1f/%d | %d-%d\n", turn,
               g.totalUnits(0), g.ownedTris(0), h[0], cnt[0][2], cnt[0][0], cnt[0][1], occ[0] ? g.totalUnits(0) / (double)occ[0] : 0., mx[0],
               g.totalUnits(1), g.ownedTris(1), h[1], cnt[1][2], cnt[1][0], cnt[1][1], occ[1] ? g.totalUnits(1) / (double)occ[1] : 0., mx[1], g.score[0], g.score[1]);
    }
}
