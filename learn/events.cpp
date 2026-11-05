// Replays a game (topjson.py text) and prints events: S turn p tri corner-was-occupied | A turn p target killed | K turn p lost(surround)
// | U turn p units tris houses occupiedHouses maxStack nTriCorners(units on corners of owned tris)
#include "../sim/engine.h"
#include <iostream>
int main() {
    string nodes, edges, us; getline(cin, nodes);
    Game g; g.league = 2;
    if (nodes.rfind("SEED ", 0) == 0) { mt19937_64 rng(atoll(nodes.c_str() + 5)); g.generate(rng); }
    else { getline(cin, edges); getline(cin, us); g.load(nodes, edges, us); }
    string line; int turn = 0;
    printf("N %d %zu\n", g.n, g.tri.size());
    while (getline(cin, line)) {
        turn++;
        size_t tab = line.find('\t');
        string c[2] = {line.substr(0, tab), tab == string::npos ? "" : line.substr(tab + 1)};
        vector<Game::Task> ts; string err;
        for (int p = 0; p < 2; p++) { vector<Game::Task> t; g.parse(p, c[p], t, err); for (auto &x : t) ts.push_back(x); }
        // run each task type and observe
        int before[2]; for (int p = 0; p < 2; p++) before[p] = g.totalUnits(p);
        for (auto &t : ts) if (t.type == 2) { Tri *tr = g.findTri(t.a, t.b, t.c); if (tr && g.canUse(*tr, t.player, 0)) printf("S %d %d %d %d %d %d\n", turn, t.player, (int)(tr - &g.tri[0]), t.a, g.units[t.player][t.a], g.units[1-t.player][t.a]); }
        for (auto &t : ts) if (t.type == 0) { Tri *tr = g.findTri(t.a, t.b, t.c); if (tr && g.canUse(*tr, t.player, 1)) printf("A %d %d %d %d\n", turn, t.player, t.d, g.units[1 - t.player][t.d]); }
        g.runTasks(ts);
        int mid[2]; for (int p = 0; p < 2; p++) mid[p] = g.totalUnits(p);
        while (g.finalizeTurn()) {}
        for (int p = 0; p < 2; p++) if (g.totalUnits(p) < mid[p]) printf("K %d %d %d\n", turn, p, mid[p] - g.totalUnits(p));
        for (int p = 0; p < 2; p++) {
            int h = 0, occ = 0, mx = 0;
            for (int v = 0; v < g.n; v++) { if (g.nodeOwner(v) == p) h++; if (g.units[p][v]) { occ++; mx = max(mx, g.units[p][v]); } }
            printf("U %d %d %d %d %d %d %d\n", turn, p, g.totalUnits(p), g.ownedTris(p), h, occ, mx);
        }
        if (getenv("SHOW") && atoi(getenv("SHOW")) <= turn && turn < atoi(getenv("SHOW")) + (getenv("SHOWN") ? atoi(getenv("SHOWN")) : 1)) {
            printf("cmd0: %s\ncmd1: %s\n", c[0].c_str(), c[1].c_str());
            printf("houses(after turn %d):", turn); for (int v = 0; v < g.n; v++) if (g.units[0][v] || g.units[1][v] || g.nodeOwner(v) >= 0) printf(" %d:%d/%d%s", v, g.units[0][v], g.units[1][v], g.nodeOwner(v) == 0 ? "A" : g.nodeOwner(v) == 1 ? "B" : ""); printf("\n");
            printf("tris:"); for (auto &t : g.tri) { int k0 = (g.nodeOwner(t.a)==0)+(g.nodeOwner(t.b)==0)+(g.nodeOwner(t.c)==0); if (t.owner >= 0 || k0 >= 2) printf(" %d-%d-%d o%d c%d%d k%d", t.a, t.b, t.c, t.owner, t.can[0], t.can[1], k0); } printf("\n");
        }
        g.score[0] = g.score[1] = 0;
    }
}
