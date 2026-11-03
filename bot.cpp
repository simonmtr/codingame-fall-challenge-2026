// Fall Challenge 2026 (TryAngle Catch) - v1 greedy triangle capturer.
#include <algorithm>
#include <array>
#include <climits>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
using namespace std;

struct Tri { int h[3]; int owner; bool meCan, oppCan; };

int main() {
    int n;
    cin >> n;
    vector<int> hx(n), hy(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; cin >> hx[id] >> hy[id]; }

    const int SPAWN_UNTIL_TURN = 0;  // spawn from owned triangles while turn < this
    int turn = 0;
    while (true) {
        turn++;
        int myScore, oppScore;
        if (!(cin >> myScore >> oppScore)) break;
        vector<int> my(n), opp(n);
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> my[id] >> opp[id]; }
        int pc; cin >> pc;
        vector<vector<int>> adj(n);
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; adj[a].push_back(b); adj[b].push_back(a); }
        int tc; cin >> tc;
        vector<Tri> tris(tc);
        for (auto &t : tris) { int mc, oc; cin >> t.h[0] >> t.h[1] >> t.h[2] >> t.owner >> mc >> oc; t.meCan = mc; t.oppCan = oc; }
        int lc; cin >> lc;
        for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }

        // all-pairs BFS distances
        vector<vector<int>> dist(n, vector<int>(n, 1000));
        for (int s = 0; s < n; s++) {
            vector<int> q{s}; dist[s][s] = 0;
            for (size_t qi = 0; qi < q.size(); qi++)
                for (int v : adj[q[qi]]) if (dist[s][v] == 1000) { dist[s][v] = dist[s][q[qi]] + 1; q.push_back(v); }
        }

        // house ownership: 0 me, 1 opp, -1 none
        vector<int> own(n, -1);
        for (int i = 0; i < n; i++) {
            bool allMe = !adj[i].empty(), allOpp = !adj[i].empty();
            for (int v : adj[i]) { if (!(my[v] > opp[v])) allMe = false; if (!(opp[v] > my[v])) allOpp = false; }
            if (allMe) own[i] = 0; else if (allOpp) own[i] = 1;
            else if (my[i] > opp[i]) own[i] = 0; else if (opp[i] > my[i]) own[i] = 1;
        }

        // units that must stay: corners of triangles I own
        vector<int> avail(my);
        for (auto &t : tris) if (t.owner == 0)
            for (int c : t.h) avail[c] = max(0, min(avail[c], my[c] - min(my[c], opp[c] + 1)));

        vector<string> cmds;

        // spawn
        if (turn < SPAWN_UNTIL_TURN) {
            for (auto &t : tris) if (t.owner == 0) {
                cmds.push_back("SPAWN " + to_string(t.h[0]) + " " + to_string(t.h[1]) + " " + to_string(t.h[2]));
                break;
            }
        }

        // targets: triangles not mine that I can capture
        struct Cand { int cost; int idx; };
        vector<Cand> cands;
        for (int i = 0; i < (int)tris.size(); i++) {
            auto &t = tris[i];
            if (t.owner == 0 || !t.meCan) continue;
            int cost = 0;
            for (int c : t.h) if (own[c] != 0) {
                int best = 1000;
                for (int u = 0; u < n; u++) if (avail[u] > 0) best = min(best, dist[u][c]);
                cost += best;
            }
            cands.push_back({cost, i});
        }
        sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.cost < b.cost; });

        vector<int> free_(avail);
        for (auto &cd : cands) {
            auto &t = tris[cd.idx];
            vector<int> tmp(free_);
            vector<array<int, 3>> moves;
            bool ok = true;
            for (int c : t.h) {
                if (own[c] == 0) continue;
                int need = opp[c] - my[c] + 1;
                if (need < 1) need = 1;
                // units already on c count toward need
                int onC = min(tmp[c], need);
                tmp[c] -= onC; need -= onC;
                while (need > 0) {
                    int bu = -1, bd = 1000;
                    for (int u = 0; u < n; u++) if (tmp[u] > 0 && dist[u][c] < bd) { bd = dist[u][c]; bu = u; }
                    if (bu < 0 || bd >= 1000) { ok = false; break; }
                    int take = min(tmp[bu], need);
                    tmp[bu] -= take; need -= take;
                    moves.push_back({bu, c, take});
                }
                if (!ok) break;
            }
            if (!ok) continue;
            free_ = tmp;
            for (auto &m : moves) cmds.push_back("MOVE " + to_string(m[0]) + " " + to_string(m[1]) + " " + to_string(m[2]));
        }

        if (cmds.empty()) cmds.push_back("WAIT");
        for (size_t i = 0; i < cmds.size(); i++) cout << (i ? ";" : "") << cmds[i];
        cout << endl;
    }
}
