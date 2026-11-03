#pragma GCC optimize("O3")
// bot9: bot8 with faster growth (bot3 GROWTH): spawns on the corner nearest the next capture and plans complete captures
// for as many triangles as the free units allow. Safe zones (ZONES) cost growth locally and stay off.
#define BOT3_GROWTH_DEFAULT 1
#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
// bot5: bot4 with a faster turn and the freed time used for more search. bot4: bot3's plan as the starting point, improved by local search that simulates the turn with the engine
// (real house ownership, surround kills, captures) against a predicted opponent move (bot3's logic from their side).
// With SEARCH=0 it plays exactly like bot3. Build the single-file submission with tools/inline.py.
// Local simulator of TryAngle Catch (port of the referee in ../referee), runs two bot executables against each other.
// Usage: sim <botA> <botB> <games> [firstSeed] [-v]   (seats alternate; botA is player 0 on even games)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <poll.h>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
using namespace std;

static const int NODE_COUNT = 50, SIDE_BORDER = 80, TOP_BORDER = 70, BOTTOM_BORDER = 190;
static const int WIDTH = 1920 - 2 * SIDE_BORDER, HEIGHT = 1080 - TOP_BORDER - BOTTOM_BORDER;
static const int NODE_MIN_DIST = 140, MIN_TRIANGLE_COUNT = 20, MAX_PATH_LENGTH = 400, MAX_ANGLE = 160;
static const double SPARSE_MIN = 0.1, SPARSE_MAX = 0.5;
static const int LEAGUE = getenv("LEAGUE") ? atoi(getenv("LEAGUE")) : 2;  // league level: 1 move/spawn, 2 +attack, 3 +paths (current Silver = 2)

struct Tri { int a, b, c; int owner = -1; bool can[2] = {true, true}; int initialOwner = -1; };

struct Game {
    int n = 0;
    int X[NODE_COUNT], Y[NODE_COUNT];
    vector<int> nb[NODE_COUNT];
    int units[2][NODE_COUNT] = {}, rem[2][NODE_COUNT] = {};
    int score[2] = {0, 0};
    vector<Tri> tri;
    bool killedSurrounded = false;

    bool adjacent(int a, int b) const { return find(nb[a].begin(), nb[a].end(), b) != nb[a].end(); }
    void addEdge(int a, int b) {
        if (adjacent(a, b)) return;
        nb[a].push_back(b); sort(nb[a].begin(), nb[a].end());
        nb[b].push_back(a); sort(nb[b].begin(), nb[b].end());
    }
    void removeEdge(int a, int b) {
        nb[a].erase(remove(nb[a].begin(), nb[a].end(), b), nb[a].end());
        nb[b].erase(remove(nb[b].begin(), nb[b].end(), a), nb[b].end());
    }
    int dist2(int a, int b) const { int dx = X[a] - X[b], dy = Y[a] - Y[b]; return dx * dx + dy * dy; }
    double dist(int a, int b) const { return sqrt((double)dist2(a, b)); }
    bool ccw(int a, int b, int c) const { return (long long)(Y[c] - Y[a]) * (X[b] - X[a]) > (long long)(Y[b] - Y[a]) * (X[c] - X[a]); }
    bool crossing(int a1, int a2, int b1, int b2) const {
        if (a1 == b1 || a2 == b1 || a1 == b2 || a2 == b2) return false;
        return ccw(a1, b1, b2) != ccw(a2, b1, b2) && ccw(a1, a2, b1) != ccw(a1, a2, b2);
    }
    bool blocked(int a, int b) const {  // would edge a-b be blocked by existing edges
        if (dist(a, b) > MAX_PATH_LENGTH) return true;
        for (int i = 0; i < n; i++) for (int j : nb[i]) if (j > i && crossing(a, b, i, j)) return true;
        return false;
    }
    bool inside(int p, int a, int b, int c) const {
        if (p == a || p == b || p == c) return false;
        bool c1 = ccw(p, a, b), c2 = ccw(p, b, c), c3 = ccw(p, c, a);
        bool hasNeg = !c1 || !c2 || !c3, hasPos = c1 || c2 || c3;
        return !(hasNeg && hasPos);
    }
    void updateTriangles() {
        vector<Tri> old = tri;
        tri.clear();
        for (int a = 0; a < n; a++) for (int b : nb[a]) for (int c : nb[b]) {
            if (!(a < b && b < c && adjacent(a, c))) continue;
            bool in = false;
            for (int p = 0; p < n && !in; p++) in = inside(p, a, b, c);
            if (in) continue;
            Tri t; t.a = a; t.b = b; t.c = c;
            for (auto &o : old) if (o.a == a && o.b == b && o.c == c) t = o;
            tri.push_back(t);
        }
    }
    vector<int> bfs(int s, int blockedNode = -1) const {
        vector<int> d(NODE_COUNT, NODE_COUNT);
        d[s] = 0; vector<int> q{s};
        for (size_t i = 0; i < q.size(); i++) for (int v : nb[q[i]]) if (d[v] == NODE_COUNT && v != blockedNode) { d[v] = d[q[i]] + 1; q.push_back(v); }
        return d;
    }
    bool stronglyConnected() const {
        for (int bl = 0; bl < n; bl++) {
            int s = bl == 0 ? 1 : 0;
            auto d = bfs(s, bl);
            int un = 0;
            for (int i = 0; i < n; i++) if (d[i] == NODE_COUNT) un++;
            if (un > 1) return false;
        }
        return true;
    }
    int mirror(int i) const { return i % 2 == 0 ? i + 1 : i - 1; }
    bool obtuse(const vector<int> &ids) const {  // triples including the last two ids
        int m = ids.size();
        for (int i = 0; i < m; i++) for (int j = i + 1; j < m; j++) for (int k = j + 1; k < m; k++) {
            if (k < m - 2) continue;  // triples involving n1 or n2 only
            double a = dist(ids[i], ids[j]), b = dist(ids[i], ids[k]), c = dist(ids[j], ids[k]);
            if (a > MAX_PATH_LENGTH || b > MAX_PATH_LENGTH || c > MAX_PATH_LENGTH) continue;
            double al = acos((b * b + c * c - a * a) / (2 * b * c)) * 180 / M_PI;
            double be = acos((a * a + c * c - b * b) / (2 * a * c)) * 180 / M_PI;
            double ga = acos((a * a + b * b - c * c) / (2 * a * b)) * 180 / M_PI;
            if (al > MAX_ANGLE || be > MAX_ANGLE || ga > MAX_ANGLE) return true;
        }
        return false;
    }

    void generate(mt19937_64 &rng) {
        auto nextInt = [&](int bound) { return (int)(rng() % (unsigned long long)bound); };
        vector<pair<int, int>> existing;
        while (true) {
            for (int i = 0; i < NODE_COUNT; i++) nb[i].clear();
            n = 0;
            set<int> nodeDistances;
            vector<int> ids;
            int tries = 0;
            while (n < NODE_COUNT && tries++ < 10000) {
                int x = SIDE_BORDER + nextInt(WIDTH), y = TOP_BORDER + nextInt(HEIGHT);
                int mx = WIDTH - 1 - (x - SIDE_BORDER) + SIDE_BORDER, my = HEIGHT - 1 - (y - TOP_BORDER) + TOP_BORDER;
                int i1 = n, i2 = n + 1;
                X[i1] = x; Y[i1] = y; X[i2] = mx; Y[i2] = my;
                bool bad = false;
                for (int k = 0; k < n && !bad; k++) bad = dist(k, i1) < NODE_MIN_DIST;
                if (bad || dist(i1, i2) < NODE_MIN_DIST || nodeDistances.count(dist2(i1, i2))) continue;
                for (int k = 0; k < n && !bad; k++) bad = nodeDistances.count(dist2(k, i1)) > 0;
                if (bad) continue;
                vector<int> l = ids; l.push_back(i1); l.push_back(i2);
                if (obtuse(l)) continue;
                nodeDistances.insert(dist2(i1, i2));
                for (int k = 0; k < n; k++) nodeDistances.insert(dist2(k, i1));
                ids = l; n += 2;
            }
            vector<tuple<double, int, int>> edges;
            for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) edges.emplace_back(dist(i, j), i, j);
            stable_sort(edges.begin(), edges.end(), [](auto &a, auto &b) { return get<0>(a) < get<0>(b); });
            existing.clear();
            for (auto &e : edges) {
                int a = get<1>(e), b = get<2>(e);
                if (blocked(a, b)) continue;
                addEdge(a, b); existing.emplace_back(a, b);
            }
            updateTriangles();
            if (stronglyConnected() && (int)tri.size() >= MIN_TRIANGLE_COUNT) break;
        }
        set<pair<int, int>> tested;
        uniform_real_distribution<double> ud(0, 1);
        int removeCount = (int)(existing.size() * (ud(rng) * (SPARSE_MAX - SPARSE_MIN) + SPARSE_MIN));
        while (removeCount > 0) {
            removeCount -= 2;
            auto e = existing[nextInt(existing.size())];
            if (tested.count(e)) continue;
            int m1 = mirror(e.first), m2 = mirror(e.second);
            pair<int, int> partner = {-1, -1};
            for (auto &f : existing) if ((f.first == m1 && f.second == m2) || (f.first == m2 && f.second == m1)) partner = f;
            tested.insert(e); tested.insert(partner);
            updateTriangles();
            removeEdge(e.first, e.second);
            if (partner.first >= 0) removeEdge(partner.first, partner.second);
            updateTriangles();
            if ((int)tri.size() >= MIN_TRIANGLE_COUNT && stronglyConnected()) {
                existing.erase(remove(existing.begin(), existing.end(), e), existing.end());
                if (partner.first >= 0) existing.erase(remove(existing.begin(), existing.end(), partner), existing.end());
            } else {
                addEdge(e.first, e.second);
                if (partner.first >= 0) addEdge(partner.first, partner.second);
            }
        }
        placeUnits();
    }
    void placeUnits() {
        vector<int> byX(n);
        for (int i = 0; i < n; i++) byX[i] = i;
        stable_sort(byX.begin(), byX.end(), [&](int a, int b) { return X[a] < X[b]; });
        memset(units, 0, sizeof units);
        for (int i = 0; i < 3; i++) { units[0][byX[i]] = 1; units[1][mirror(byX[i])] = 1; }
        updateTriangles();
        while (finalizeTurn()) {}
    }
    // load map from the "nodes=", "edges=", "units=" strings of a game log
    void load(const string &nodes, const string &edges, const string &us) {
        n = 0; for (int i = 0; i < NODE_COUNT; i++) nb[i].clear();
        auto split = [](const string &s, char c) { vector<string> r; string cur; for (char ch : s) { if (ch == c) { r.push_back(cur); cur.clear(); } else cur += ch; } r.push_back(cur); return r; };
        for (auto &p : split(nodes, '_')) { int x, y; sscanf(p.c_str(), "%d,%d", &x, &y); X[n] = x; Y[n] = y; n++; }
        for (auto &p : split(edges, '_')) { int a, b; if (sscanf(p.c_str(), "%d,%d", &a, &b) == 2) addEdge(a, b); }
        memset(units, 0, sizeof units);
        int i = 0; for (auto &p : split(us, '_')) { sscanf(p.c_str(), "%d,%d", &units[0][i], &units[1][i]); i++; }
        updateTriangles();
        while (finalizeTurn()) {}
    }

    int nodeOwner(int v) const {
        if (!nb[v].empty()) {
            bool a0 = true, a1 = true;
            for (int w : nb[v]) { if (!(units[0][w] > units[1][w])) a0 = false; if (!(units[1][w] > units[0][w])) a1 = false; }
            if (a0) return 0;
            if (a1) return 1;
        }
        if (units[0][v] > units[1][v]) return 0;
        if (units[1][v] > units[0][v]) return 1;
        return -1;
    }
    bool surroundNodes() {
        if (killedSurrounded) return false;
        killedSurrounded = true;
        vector<bool> adv[2];
        for (int i = 0; i < 2; i++) { adv[i].assign(n, false); for (int v = 0; v < n; v++) adv[i][v] = units[i][v] > units[1 - i][v]; }
        bool res = false;
        for (int i = 0; i < 2; i++) for (int v = 0; v < n; v++) {
            if (units[i][v] > 0 && !nb[v].empty()) {
                bool all = true;
                for (int w : nb[v]) if (!adv[1 - i][w]) { all = false; break; }
                if (all) { units[i][v] = 0; res = true; }
            }
        }
        return res;
    }
    bool captureTriangles() {
        bool res = false;
        for (auto &t : tri) {
            int old = t.owner;
            for (int p = 0; p < 2; p++)
                if (t.can[p] && nodeOwner(t.a) == p && nodeOwner(t.b) == p && nodeOwner(t.c) == p) t.owner = p;
            if (t.owner != old) res = true;
        }
        return res;
    }
    bool finalizeTurn() {
        memcpy(rem, units, sizeof units);
        for (auto &t : tri) for (int i = 0; i < 2; i++) {
            if (t.owner != -1) t.can[i] = t.owner != i;
            else t.can[i] = t.can[i] || (units[i][t.a] == 0 && units[i][t.b] == 0 && units[i][t.c] == 0);
        }
        if (surroundNodes() || captureTriangles()) return true;
        for (auto &t : tri) { if (t.owner != -1) score[t.owner]++; t.initialOwner = t.owner; }
        return false;
    }
    Tri *findTri(int a, int b, int c) {
        for (auto &t : tri) if ((t.a == a || t.b == a || t.c == a) && (t.a == b || t.b == b || t.c == b) && (t.a == c || t.b == c || t.c == c)) return &t;
        return nullptr;
    }
    bool canUse(const Tri &t, int p, int u) const {
        return t.owner == p && t.initialOwner == p && rem[p][t.a] >= u && rem[p][t.b] >= u && rem[p][t.c] >= u;
    }
    void useTri(Tri &t, int u) {
        int p = t.owner;
        for (int v : {t.a, t.b, t.c}) { int take = min(u, units[p][v]); units[p][v] -= take; rem[p][v] -= take; }
        t.can[p] = false; t.owner = -1;
    }
    bool triHasNeighbor(const Tri &t, int v) const { return adjacent(t.a, v) || adjacent(t.b, v) || adjacent(t.c, v); }
    bool triHasNode(const Tri &t, int v) const { return t.a == v || t.b == v || t.c == v; }

    // ---- tasks ----
    struct Task { int type; int player; int a = 0, b = 0, c = 0, d = 0; int cost = 0; };  // 0 attack,1 move,2 spawn,3 add,4 remove
    bool canApplyStrict(Task &t) {
        switch (t.type) {
            case 1: { if (t.a == t.b || rem[t.player][t.a] <= 0) return false; return true; }
            case 2: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 0); }
            case 0: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && triHasNeighbor(*tr, t.d); }
            case 3: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && !adjacent(t.a, t.d) && !blocked(t.a, t.d); }
            case 4: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && adjacent(t.a, t.d) && !triHasNode(*tr, t.d); }
        }
        return false;
    }
    void applyTask(Task &t) {
        int p = t.player;
        if (t.type == 1) {
            int amount = min(t.d, rem[p][t.a]);
            if (amount <= 0) return;
            auto d = bfs(t.b);
            for (int nx : nb[t.a]) if (d[nx] < d[t.a]) { units[p][t.a] -= amount; rem[p][t.a] -= amount; units[p][nx] += amount; return; }
        } else if (t.type == 2) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 0); units[p][t.a]++;
        } else if (t.type == 0) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1);
            units[1 - p][t.d] = 0; rem[1 - p][t.d] = 0;
        } else if (t.type == 3) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1); addEdge(t.a, t.d); updateTriangles();
        } else if (t.type == 4) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1); removeEdge(t.a, t.d); updateTriangles();
        }
    }
    // parse commands; returns false if the player must lose (critical error)
    bool parse(int p, const string &line, vector<Task> &out, string &err) {
        stringstream ss(line); string cmd;
        while (getline(ss, cmd, ';')) {
            stringstream cs(cmd); vector<string> tok; string w;
            while (cs >> w) tok.push_back(w);
            if (tok.empty()) continue;
            for (auto &ch : tok[0]) ch = toupper(ch);
            const string &k = tok[0];
            if (k == "WAIT" || k == "MSG" || k == "LINE" || k == "RECT" || k == "CIRCLE" || k == "TEXT") continue;
            int need = k == "MOVE" ? 4 : k == "SPAWN" ? 4 : k == "ATTACK" ? 5 : (k == "ADD_PATH" || k == "REMOVE_PATH") ? 5 : -1;
            if (need < 0 || (int)tok.size() != need) { err = "Unknown command: " + cmd; return false; }
            int v[4] = {0, 0, 0, 0};
            for (int i = 1; i < need; i++) { char *e; v[i - 1] = strtol(tok[i].c_str(), &e, 10); if (*e) { err = "Unknown command: " + cmd; return false; } }
            Task t; t.player = p;
            t.a = v[0]; t.b = v[1]; t.c = v[2]; t.d = v[3];
            if (k == "MOVE") { t.type = 1; t.d = v[2]; t.c = 0; if (t.a < 0 || t.a >= n || t.b < 0 || t.b >= n || t.d <= 0) continue; }
            else {
                int cnt = k == "SPAWN" ? 3 : 4;
                bool bad = false; for (int i = 0; i < cnt; i++) if (v[i] < 0 || v[i] >= n) bad = true;
                if (bad) continue;
                t.type = k == "SPAWN" ? 2 : k == "ATTACK" ? 0 : k == "ADD_PATH" ? 3 : 4;
                if (t.type == 3) t.cost = dist2(t.a, t.d);
                if (t.type == 0 && LEAGUE < 2) continue;
                if (t.type >= 3 && LEAGUE < 3) continue;
            }
            if (!canApplyStrict(t)) continue;
            out.push_back(t);
        }
        return true;
    }
    void runTasks(vector<Task> tasks) {
        while (true) {
            // peek: drop inapplicable, pick lowest priority group
            vector<Task> keep;
            for (auto &t : tasks) if (canApplyStrict(t)) keep.push_back(t);
            tasks = keep;
            if (tasks.empty()) return;
            int prio = 99;
            for (auto &t : tasks) prio = min(prio, t.type);
            vector<Task> group, rest;
            for (auto &t : tasks) (t.type == prio ? group : rest).push_back(t);
            stable_sort(group.begin(), group.end(), [](const Task &x, const Task &y) { return x.cost < y.cost; });
            killedSurrounded = false;
            vector<Task> toApply, leftover;
            for (int p = 0; p < 2; p++) {
                bool stop = false;
                for (auto &t : group) {
                    if (t.player != p) continue;
                    if (stop) { leftover.push_back(t); continue; }
                    if (!canApplyStrict(t)) continue;
                    toApply.push_back(t);
                    if (prio == 0 || prio >= 3) stop = true;  // not allowMultiplePerFrame
                }
            }
            stable_sort(toApply.begin(), toApply.end(), [](const Task &x, const Task &y) { return x.cost < y.cost; });
            for (auto &t : toApply) {
                if (prio == 3 && (adjacent(t.a, t.d) || blocked(t.a, t.d))) continue;
                if ((prio == 1 || prio == 2) && !canApplyStrict(t)) continue;
                applyTask(t);
            }
            tasks = rest;
            for (auto &t : leftover) tasks.push_back(t);
        }
    }
    string input(int p, bool initial, bool allowNew) const {
        stringstream sb;
        if (initial) { sb << n << "\n"; for (int i = 0; i < n; i++) sb << i << " " << X[i] << " " << Y[i] << "\n"; }
        vector<pair<int, int>> links;
        for (int i = 0; i < n; i++) for (int j : nb[i]) if (j > i) links.emplace_back(i, j);
        vector<pair<int, int>> can;
        if (allowNew) for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (!adjacent(i, j) && !blocked(i, j)) can.emplace_back(i, j);
        sb << score[p] << " " << score[1 - p] << "\n";
        for (int i = 0; i < n; i++) sb << i << " " << units[p][i] << " " << units[1 - p][i] << "\n";
        sb << links.size() << "\n";
        for (auto &l : links) sb << l.first << " " << l.second << "\n";
        sb << tri.size() << "\n";
        for (auto &t : tri) {
            int o = t.owner == -1 ? -1 : (t.owner == p ? 0 : 1);
            sb << t.a << " " << t.b << " " << t.c << " " << o << " " << (t.can[p] ? 1 : 0) << " " << (t.can[1 - p] ? 1 : 0) << "\n";
        }
        sb << can.size() << "\n";
        for (auto &l : can) sb << l.first << " " << l.second << "\n";
        return sb.str();
    }
    int ownedTris(int p) const { int c = 0; for (auto &t : tri) if (t.owner == p) c++; return c; }
    int totalUnits(int p) const { int c = 0; for (int i = 0; i < n; i++) c += units[p][i]; return c; }
};

#define BOT3_NO_MAIN
// bot3: starts from the Bronze boss logic (referee/config/level3/Boss.cs) with tunable parameters (env vars) for experiments.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <queue>
#include <random>
#include <sstream>
#include <string>
#include <vector>
using namespace std;
namespace boss {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int ATK_UNITS = envd("ATK_UNITS", 10), ATK_OPP = envd("ATK_OPP", 5), SPAWN_CAP = envd("SPAWN_CAP", 50), ATK_MULTI = envd("ATK_MULTI", 3);
// spawning: keep at least SPAWN_MIN_TRIS owned triangles unspent, no spawns from SPAWN_STOP_TURN on
static const int SPAWN_MIN_TRIS = envd("SPAWN_MIN_TRIS", 0), SPAWN_STOP_TURN = envd("SPAWN_STOP_TURN", 201);
// movement: WANDER 1 = boss behaviour (idle units walk randomly), 0 = idle units stay; SAFE 1 = re-route units that would be surrounded
static const int WANDER = envd("WANDER", 1), SAFE = envd("SAFE", 1);
// GOALS 1 = idle units walk to the nearest house that needs units (capturable corner or enemy-held house) instead of randomly,
// and always leave corners of used triangles so those can be recaptured
#ifndef BOT3_GOALS_DEFAULT
#define BOT3_GOALS_DEFAULT 1
#endif
// GOALS 2 = formation: first send idle units to houses chosen so that few units own many houses (an empty house is owned
// when all its neighbours are held), then GOALS 1 for the rest
#ifndef BOT3_ZONES_DEFAULT
#define BOT3_ZONES_DEFAULT 0
#endif
// ZONES 1: houses with an enemy unit 1-2 steps away are contested (an enemy 3+ steps away cannot capture, surround or
// attack there within 2 turns). Contested corners of my triangles get guards (enemy units on or next to the corner + 1)
// if the units within one step can cover it, else they are given up; captures prefer safe triangles; an enemy stack that
// could take a corner of my triangle is attacked from ZONE_ATK units.
static const int ZONES = envd("ZONES", BOT3_ZONES_DEFAULT), ZONE_ATK = envd("ZONE_ATK", 3), ZONE_GUARDS = envd("ZONE_GUARDS", 1), ZONE_GUARD_SUM = envd("ZONE_GUARD_SUM", 1), ZONE_PREFER = envd("ZONE_PREFER", 1);
#ifndef BOT3_GROWTH_DEFAULT
#define BOT3_GROWTH_DEFAULT 0
#endif
// growth: GROWTH_SPAWN spawns on the corner nearest the next capturable corner (the new unit moves next turn);
// GROWTH_MULTI plans complete captures (all three corners) for as many triangles as the free units allow, not just one
static const int GROWTH_SPAWN = envd("GROWTH_SPAWN", BOT3_GROWTH_DEFAULT), GROWTH_MULTI = envd("GROWTH_MULTI", BOT3_GROWTH_DEFAULT);
static const int GOALS = envd("GOALS", BOT3_GOALS_DEFAULT), GOAL_ENEMY = envd("GOAL_ENEMY", 1), GOAL_STRICT = envd("GOAL_STRICT", 0);  // strict acceptance lost 44% in the simulator

struct Node { int id, x, y; vector<int> nb; int my = 0, opp = 0; int dist[50]; };
struct Tri { int c[3]; int owner; bool meCan, oppCan; };
static vector<Node> nodes;
static mt19937 rng(0);
static int rnd(int n) { return rng() % n; }

static bool ccw(const Node &a, const Node &b, const Node &c) { return (c.y - a.y) * (b.x - a.x) > (b.y - a.y) * (c.x - a.x); }
static bool isCrossing(int a1, int b1, int a2, int b2) {
    int s[4] = {a1, b1, a2, b2};
    sort(s, s + 4);
    if (unique(s, s + 4) - s < 4) return false;
    auto &A = nodes[a1], &B = nodes[b1], &C = nodes[a2], &D = nodes[b2];
    return ccw(A, C, D) != ccw(B, C, D) && ccw(A, B, A) != ccw(A, B, D);
}
static bool canConnect(int a, int to) {
    double dx = nodes[a].x - nodes[to].x, dy = nodes[a].y - nodes[to].y;
    if (sqrt(dx * dx + dy * dy) > 400) return false;
    for (auto &n2a : nodes) for (int n2b : n2a.nb) if (isCrossing(a, to, n2a.id, n2b)) return false;
    return true;
}
static string move(int from, int target) {
    if (from == target) return "";
    int best = -1;
    for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
    return "MOVE " + to_string(from) + " " + to_string(best) + " 1";
}
static double score(const vector<Tri> &tris, const vector<int> &moveTo) {
    double r = 0; int cnt[50] = {};
    for (int t : moveTo) cnt[t]++;
    for (auto &t : tris) {
        if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) r++;
        else if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) r += 0.5;
    }
    return r;
}

static int n;

// Greedy formation: choose houses S to hold so that S plus the houses whose neighbours are all in S cover as many
// triangle corners as possible (sum of covered corners squared per triangle), per walking distance of the units.
// Assigns idle units (targets == -1) to the chosen houses.
static void formation(const vector<Tri> &tris, const vector<int> &cells, vector<int> &targets, const vector<char> &mustLeave) {
    vector<char> inS(n, 0), inO(n, 0);
    vector<int> missing(n);  // neighbours not in S
    for (int v = 0; v < n; v++) missing[v] = nodes[v].nb.size();
    vector<vector<int>> triOf(n);
    vector<int> k(tris.size(), 0);
    vector<char> counts(tris.size(), 0);
    for (size_t t = 0; t < tris.size(); t++) {
        counts[t] = tris[t].owner == 0 || tris[t].meCan;
        for (int c : tris[t].c) triOf[c].push_back(t);
    }
    auto addToO = [&](int v, vector<pair<int, int>> *undo) {
        if (inO[v]) return;
        inO[v] = 1;
        for (int t : triOf[v]) if (counts[t]) { if (undo) undo->push_back({t, k[t]}); k[t]++; }
    };
    auto addToS = [&](int h) {
        inS[h] = 1;
        addToO(h, nullptr);
        for (int w : nodes[h].nb) if (--missing[w] == 0 && !inS[w]) addToO(w, nullptr);
    };
    auto gainOf = [&](int h) {  // coverage gain of adding h to S, without changing state
        double g = 0;
        vector<int> joined;
        if (!inO[h]) joined.push_back(h);
        for (int w : nodes[h].nb) if (!inS[w] && !inO[w] && missing[w] == 1) joined.push_back(w);
        map<int, int> extra;
        for (int v : joined) for (int t : triOf[v]) if (counts[t]) extra[t]++;
        for (auto &e : extra) { int a = k[e.first], b = a + e.second; g += b * b - a * a; }
        return g;
    };
    // houses already targeted by planned moves are held
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0 && !inS[targets[i]]) addToS(targets[i]);
    vector<int> idle;
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) idle.push_back(i);
    while (!idle.empty()) {
        int bestH = -1; double bestScore = 0; vector<int> bestUnits;
        for (int h = 0; h < n; h++) {
            if (inS[h] || mustLeave[h] || nodes[h].nb.empty()) continue;
            int need = nodes[h].opp + 1;
            if (need > (int)idle.size()) continue;
            double g = gainOf(h);
            if (g <= 0) continue;
            vector<int> order(idle);
            nth_element(order.begin(), order.begin() + (need - 1), order.end(), [&](int a, int b) { return nodes[h].dist[cells[a]] < nodes[h].dist[cells[b]]; });
            double cost = 0;
            for (int j = 0; j < need; j++) cost += nodes[h].dist[cells[order[j]]];
            if (cost >= 1000) continue;
            double sc = g / (1.0 + cost);
            if (sc > bestScore) { bestScore = sc; bestH = h; bestUnits.assign(order.begin(), order.begin() + need); }
        }
        if (bestH < 0) break;
        addToS(bestH);
        for (int u : bestUnits) { targets[u] = bestH; idle.erase(find(idle.begin(), idle.end(), u)); }
    }
}

static void bossInit(istream &cin) {
    cin >> n;
    nodes.resize(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; nodes[id].id = id; cin >> nodes[id].x >> nodes[id].y; }
}
// one turn of the boss-derived logic: parses one turn of input from `cin`, returns the command line ("" at end of input)
static string bossTurn(istream &cin, int turn) {
    {
        int s0, s1; if (!(cin >> s0 >> s1)) return "";
        for (auto &nd : nodes) { nd.nb.clear(); nd.my = nd.opp = 0; }
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> nodes[id].my >> nodes[id].opp; }
        int pc; cin >> pc;
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; nodes[a].nb.push_back(b); nodes[b].nb.push_back(a); }
        int tc; cin >> tc;
        vector<Tri> tris(tc);
        for (auto &t : tris) { int m, o; cin >> t.c[0] >> t.c[1] >> t.c[2] >> t.owner >> m >> o; t.meCan = m; t.oppCan = o; }
        int lc; cin >> lc; for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
        for (auto &nd : nodes) {
            for (int i = 0; i < 50; i++) nd.dist[i] = 1000;
            queue<int> q; q.push(nd.id); nd.dist[nd.id] = 0;
            while (!q.empty()) { int c = q.front(); q.pop(); for (int v : nodes[c].nb) if (nd.dist[v] == 1000) { nd.dist[v] = nd.dist[c] + 1; q.push(v); } }
        }
        vector<int> cells;
        for (auto &nd : nodes) for (int i = 0; i < nd.my; i++) cells.push_back(nd.id);
        vector<int> enemyDist(n, 1000);  // steps from the nearest enemy unit
        for (int e = 0; e < n; e++) if (nodes[e].opp > 0) for (int h = 0; h < n; h++) enemyDist[h] = min(enemyDist[h], nodes[e].dist[h]);
        auto contested = [&](int h) { return enemyDist[h] <= 2; };
        string solution;
        auto neighborsOf = [&](const Tri &t) { vector<int> r; for (int c : t.c) for (int v : nodes[c].nb) r.push_back(v); return r; };
        if ((int)cells.size() > ATK_UNITS || ZONES) {
            // candidate attacks: owned triangle with a unit on every corner, target = adjacent house with enough opponent units
            struct Atk { int ti, target, kill; };
            vector<Atk> cand;
            for (int i = 0; i < tc; i++) {
                if (!(tris[i].owner == 0 && nodes[tris[i].c[0]].my > 0 && nodes[tris[i].c[1]].my > 0 && nodes[tris[i].c[2]].my > 0)) continue;
                int bt = -1;
                for (int v : neighborsOf(tris[i])) if (bt < 0 || nodes[v].opp > nodes[bt].opp) bt = v;
                int thr = (int)cells.size() > ATK_UNITS ? ATK_OPP : 1000;
                if (ZONES && bt >= 0)  // the stack could take a corner of this triangle next turn
                    for (int c : tris[i].c) if (find(nodes[c].nb.begin(), nodes[c].nb.end(), bt) != nodes[c].nb.end() && nodes[bt].opp > nodes[c].my) thr = min(thr, ZONE_ATK);
                if (bt >= 0 && nodes[bt].opp >= thr) cand.push_back({i, bt, nodes[bt].opp});
            }
            sort(cand.begin(), cand.end(), [](const Atk &x, const Atk &y) { return x.kill > y.kill; });
            int used = 0; vector<int> hit, spent(n, 0);
            for (auto &c : cand) {
                if (used >= ATK_MULTI) break;
                if (find(hit.begin(), hit.end(), c.target) != hit.end()) continue;
                bool ok = true;
                for (int h : tris[c.ti].c) if (nodes[h].my - spent[h] < 1) ok = false;
                if (!ok) continue;
                for (int h : tris[c.ti].c) spent[h]++;
                hit.push_back(c.target); used++;
                solution += "ATTACK " + to_string(tris[c.ti].c[0]) + " " + to_string(tris[c.ti].c[1]) + " " + to_string(tris[c.ti].c[2]) + " " + to_string(c.target) + ";";
                tris[c.ti].owner = -1;
            }
            for (int h = 0; h < n; h++) for (int k = 0; k < spent[h]; k++) {
                auto it = find(cells.begin(), cells.end(), h);
                if (it != cells.end()) cells.erase(it);
                nodes[h].my--;
            }
        }
        // guards for contested corners of my triangles, taken out of the capture planning and the random drift
        vector<int> guardFrom, guardTo;
        if (ZONES && ZONE_GUARDS) {
            vector<int> need(n, 0);
            for (auto &t : tris) if (t.owner == 0)
                for (int c : t.c) if (contested(c)) {
                    int threat = nodes[c].opp;
                    for (int w : nodes[c].nb) threat = ZONE_GUARD_SUM ? threat + nodes[w].opp : max(threat, nodes[w].opp);
                    need[c] = max(need[c], threat + 1);
                }
            for (int c = 0; c < n; c++) {
                if (need[c] == 0) continue;
                int avail = count(cells.begin(), cells.end(), c);
                for (int w : nodes[c].nb) avail += count(cells.begin(), cells.end(), w);
                if (avail < need[c]) continue;  // cannot be held: give it up
                int left = need[c];
                vector<int> from = {c};
                for (int w : nodes[c].nb) from.push_back(w);
                for (int f : from) while (left > 0) {
                    auto it = find(cells.begin(), cells.end(), f);
                    if (it == cells.end()) break;
                    cells.erase(it); guardFrom.push_back(f); guardTo.push_back(c); left--;
                }
            }
        }
        int bestCost = 4000;  // 4 x max distance + contested corners (ZONES), lower is better
        vector<int> moveFrom, moveTo;
        if (cells.size() >= 3) {
            for (auto &t : tris) {
                if (!(t.owner != 0 && t.meCan)) continue;
                int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
                for (auto &pm : perms) {
                    vector<int> sources, free_(cells), corners = {t.c[pm[0]], t.c[pm[1]], t.c[pm[2]]};
                    int cur = 0;
                    for (int target : corners) {
                        int idx = 0;
                        for (size_t i = 1; i < free_.size(); i++) if (nodes[target].dist[free_[i]] < nodes[target].dist[free_[idx]]) idx = i;
                        sources.push_back(free_[idx]); free_.erase(free_.begin() + idx);
                        cur = max(cur, nodes[sources.back()].dist[target]);
                    }
                    int key = 4 * cur;
                    if (ZONES && ZONE_PREFER) for (int c : t.c) key += contested(c);
                    if (key < bestCost) { bestCost = key; moveFrom = sources; moveTo = corners; }
                }
            }
        }
        if (GROWTH_MULTI && !moveFrom.empty()) {
            vector<int> freeCells(cells);
            for (int f : moveFrom) { auto it = find(freeCells.begin(), freeCells.end(), f); if (it != freeCells.end()) freeCells.erase(it); }
            vector<char> planned(n, 0);
            for (int c : moveTo) planned[c] = 1;
            while (true) {
                int bestKey = 1 << 30; vector<int> bf, bt;
                for (auto &t : tris) {
                    if (!(t.owner != 0 && t.meCan)) continue;
                    vector<int> need;
                    for (int c : t.c) if (!planned[c]) need.push_back(c);
                    if (need.empty() || need.size() > freeCells.size()) continue;
                    vector<int> fr(freeCells), from;
                    int key = 0;
                    for (int c : need) {  // nearest free unit per missing corner
                        int idx = 0;
                        for (size_t i = 1; i < fr.size(); i++) if (nodes[c].dist[fr[i]] < nodes[c].dist[fr[idx]]) idx = i;
                        key = max(key, nodes[c].dist[fr[idx]]);
                        from.push_back(fr[idx]); fr.erase(fr.begin() + idx);
                    }
                    if (ZONES && ZONE_PREFER) key = 4 * key + (int)need.size();
                    if (key < bestKey && key < 1000) { bestKey = key; bf = from; bt = need; }
                }
                if (bf.empty()) break;
                for (size_t k = 0; k < bf.size(); k++) {
                    moveFrom.push_back(bf[k]); moveTo.push_back(bt[k]); planned[bt[k]] = 1;
                    freeCells.erase(find(freeCells.begin(), freeCells.end(), bf[k]));
                }
            }
        }
        // Mutate
        vector<int> targets(cells.size(), -1);
        for (size_t i = 0; i < moveFrom.size(); i++)
            for (size_t j = 0; j < targets.size(); j++) if (targets[j] == -1 && cells[j] == moveFrom[i]) { targets[j] = moveTo[i]; break; }
        if (GOALS) {
            // demand: units a house still needs (corner of a capturable triangle I don't hold, or enemy-held house)
            vector<int> demand(n, 0);
            vector<char> mustLeave(n, 0);  // corner of a used triangle that my units keep from being recaptured
            for (auto &t : tris) {
                if (t.owner != 0 && t.meCan)
                    for (int c : t.c) if (nodes[c].my <= nodes[c].opp) demand[c] = max(demand[c], nodes[c].opp - nodes[c].my + 1);
                if (t.owner != 0 && !t.meCan) for (int c : t.c) if (nodes[c].my > 0) mustLeave[c] = 1;
            }
            if (GOAL_ENEMY) for (int h = 0; h < n; h++) if (nodes[h].opp > nodes[h].my) demand[h] = max(demand[h], nodes[h].opp - nodes[h].my + 1);
            for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0) demand[targets[i]]--;
            if (GOALS == 2) formation(tris, cells, targets, mustLeave);
            for (size_t i = 0; i < targets.size(); i++) {
                if (targets[i] != -1) continue;
                int from = cells[i], goal = -1;
                for (int h = 0; h < n; h++) {
                    if (demand[h] <= 0 || (h == from && mustLeave[from])) continue;
                    if (goal < 0 || nodes[h].dist[from] < nodes[goal].dist[from]) goal = h;
                }
                if (goal >= 0 && nodes[goal].dist[from] < 1000) { targets[i] = goal; demand[goal]--; }
                else if (mustLeave[from]) { auto &nb = nodes[from].nb; targets[i] = nb[rnd(nb.size())]; }
                else targets[i] = from;
            }
        }
        for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) {
            auto &nb = nodes[cells[i]].nb;
            targets[i] = WANDER ? nb[rnd(nb.size())] : cells[i];
        }
        double sc = score(tris, targets);
        for (int mut = 0; mut < 10000 && !targets.empty(); mut++) {
            int idx = rnd(targets.size());
            int backup = targets[idx];
            auto &nb = nodes[cells[idx]].nb;
            int r = rnd(nb.size() + (WANDER ? 0 : 1));
            targets[idx] = r < (int)nb.size() ? nb[r] : cells[idx];
            double ns = score(tris, targets);
            if (WANDER && !(GOALS && GOAL_STRICT) ? ns >= sc : ns > sc) sc = ns; else targets[idx] = backup;
        }
        if (SAFE) {
            // where each unit ends this turn; re-route units whose house would have every neighbour held by more opponent units
            auto hopOf = [&](int from, int target) {
                if (from == target) return from;
                int best = -1;
                for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
                return best;
            };
            vector<int> after(n, 0), hop(cells.size());
            for (size_t i = 0; i < cells.size(); i++) { hop[i] = hopOf(cells[i], targets[i]); after[hop[i]]++; }
            auto endangered = [&](int d) {
                if (nodes[d].nb.empty()) return false;
                for (int w : nodes[d].nb) if (!(nodes[w].opp > after[w])) return false;
                return true;
            };
            for (int pass = 0; pass < 2; pass++)
                for (size_t i = 0; i < cells.size(); i++) {
                    if (!endangered(hop[i])) continue;
                    vector<int> alts = {cells[i]};
                    for (int v : nodes[cells[i]].nb) alts.push_back(v);
                    for (int c : alts) {
                        after[hop[i]]--; after[c]++;
                        if (!endangered(c)) { hop[i] = c; targets[i] = c; break; }
                        after[c]--; after[hop[i]]++;
                    }
                }
        }
        for (size_t i = 0; i < cells.size(); i++) solution += (i ? ";" : "") + move(cells[i], targets[i]);
        for (size_t i = 0; i < guardFrom.size(); i++) solution += ";" + move(guardFrom[i], guardTo[i]);
        int unitCount = cells.size();
        // spend the most threatened triangles first, keep SPAWN_MIN_TRIS of the safest ones
        vector<int> owned;
        for (int i = 0; i < tc; i++) if (tris[i].owner == 0) owned.push_back(i);
        auto danger = [&](int ti) { int d = 0; for (int v : neighborsOf(tris[ti])) d += nodes[v].opp; return d; };
        stable_sort(owned.begin(), owned.end(), [&](int a, int b) { return danger(a) > danger(b); });
        int spendable = turn < SPAWN_STOP_TURN ? max(0, (int)owned.size() - SPAWN_MIN_TRIS) : 0;
        for (int k = 0; k < spendable; k++) {
            auto &t = tris[owned[k]];
            if (unitCount++ < SPAWN_CAP) {
                vector<int> corners = {t.c[0], t.c[1], t.c[2]};
                stable_sort(corners.begin(), corners.end(), [&](int a, int b) {
                    int ca = count(targets.begin(), targets.end(), a), cb = count(targets.begin(), targets.end(), b);
                    if (ca != cb) return ca < cb;
                    return nodes[a].nb.size() > nodes[b].nb.size();
                });
                double best = -1e9; int spawn = corners[0], bestNext = 1 << 30;
                for (int c : corners) {
                    targets.push_back(c); double ts = score(tris, targets); targets.pop_back();
                    int next = 0;
                    if (GROWTH_SPAWN) {  // steps to the nearest corner of a triangle I can capture and do not hold
                        next = 1000;
                        for (auto &u : tris) if (u.owner != 0 && u.meCan) for (int x : u.c) if (nodes[x].my <= nodes[x].opp) next = min(next, nodes[x].dist[c]);
                    }
                    if (next < bestNext || (next == bestNext && ts > best)) { bestNext = next; best = ts; spawn = c; }
                }
                int o[2], m = 0; for (int c : t.c) if (c != spawn) o[m++] = c;
                solution += ";SPAWN " + to_string(spawn) + " " + to_string(o[0]) + " " + to_string(o[1]);
                targets.push_back(spawn);
            }
        }
        if (solution.empty()) solution = "WAIT";
        return solution;
    }
}
}  // namespace boss

#ifndef BOT3_NO_MAIN
int main() {
    boss::bossInit(cin);
    for (int turn = 1;; turn++) {
        string out = boss::bossTurn(cin, turn);
        if (out.empty()) break;
        cout << out << endl;
    }
}
#endif
#include <array>
#include <chrono>
#include <iostream>

namespace planner {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int SEARCH = envd("SEARCH", 1);
static const int OPP_MODEL = envd("OPP_MODEL", 1);  // 1: opponent plays bot3 logic, 0: opponent stands still
static const double BUDGET_MS = envd("BUDGET_MS", 35);
// local machines are much faster than CodinGame (measured about 7x with the O3 pragma); the simulator sets SPEEDUP=7
// so that local games get the search work of an online turn
static const double SPEEDUP = envd("SPEEDUP", 1);
// fast turn simulation; FASTCHECK compares it with the engine
static const int FAST = envd("FAST", 1), FASTCHECK = envd("FASTCHECK", 0);
// iterated local search after the first optimum: kick KICK random variables of the best plan, climb again, keep if better
static const int ILS = envd("ILS", 1), KICK = envd("KICK", 2);
#ifndef BOT5_KILLS_DEFAULT
#define BOT5_KILLS_DEFAULT 0
#endif
// KILLS 1: try group moves that surround an enemy stack (every neighbour of it held by more of our units)
static const int KILLS = envd("KILLS", BOT5_KILLS_DEFAULT);
#ifndef BOT5_DEFENCE_DEFAULT
#define BOT5_DEFENCE_DEFAULT 0
#endif
// DEFENCE 1: penalise stacks the opponent can surround next turn (W_THREAT per unit, replaces the W_RISK exposure term)
// and try escape and reinforcement group moves for them
static const int DEFENCE = envd("DEFENCE", BOT5_DEFENCE_DEFAULT);
static const double W_THREAT = envd("W_THREAT", 8);
#ifndef BOT5_EXPAND_DEFAULT
#define BOT5_EXPAND_DEFAULT 0
#endif
// EXPAND 1: for the first EXPAND_TURNS turns, value held houses more (+EXPAND_HOUSE) and my capturable corners more
// (x EXPAND_CORNER), so units spread out and claim ground early
static const int EXPAND = envd("EXPAND", BOT5_EXPAND_DEFAULT), EXPAND_TURNS = envd("EXPAND_TURNS", 40);
static const double EXPAND_HOUSE = envd("EXPAND_HOUSE", 4), EXPAND_CORNER = envd("EXPAND_CORNER", 2);
#ifndef BOT5_ENDGAME_DEFAULT
#define BOT5_ENDGAME_DEFAULT 0
#endif
// ENDGAME 1: over the last ENDGAME_TURNS turns, units (and threats to them) are worth less in proportion to the turns
// left, since a late unit cannot earn back the triangle income spent on it
static const int ENDGAME = envd("ENDGAME", BOT5_ENDGAME_DEFAULT), ENDGAME_TURNS = envd("ENDGAME_TURNS", 30);
static const double MARGIN = envd("MARGIN", 2);  // minimum eval gain to deviate from the current plan
static const double W_TRI = envd("W_TRI", 10), W_UNIT = envd("W_UNIT", 12), W_HOUSE = envd("W_HOUSE", 2),
                    W_CORNER = envd("W_CORNER", 1.5), W_OPP = envd("W_OPP", 1), W_RISK = envd("W_RISK", 8),
                    W_SCORE = envd("W_SCORE", 1);

static const int PATHS = envd("PATHS", 1), PATH_OPTS = envd("PATH_OPTS", 12);  // path commands, max ADD_PATH options per triangle

static Game base;
static vector<pair<int, int>> linkable;  // possible new paths this turn (only listed in leagues with path commands)
static bool pathsOn = false;

// my units the opponent could surround next turn: every neighbour of their house is opponent-held already, or could get
// an opponent majority from opponent units one step away (each neighbour checked on its own)
static int threatenedUnits(const int *u0, const int *u1, const uint64_t *nbm, int n) {
    int total = 0;
    for (int h = 0; h < n; h++) {
        if (u0[h] == 0 || !nbm[h]) continue;
        bool all = true;
        for (uint64_t m = nbm[h]; m && all; m &= m - 1) {
            int w = __builtin_ctzll(m);
            if (u1[w] > u0[w]) continue;
            int need = u0[w] - u1[w] + 1, avail = 0;
            for (uint64_t z = nbm[w]; z; z &= z - 1) { int x = __builtin_ctzll(z); if (x != h) avail += u1[x]; }
            if (avail < need) all = false;
        }
        if (all) total += u0[h];
    }
    return total;
}

static double wHouse, wCorner, wUnit, wThreat;  // this turn's weights (see EXPAND and ENDGAME)

static double evaluate(const Game &g) {
    double v = W_SCORE * (g.score[0] - g.score[1]);
    v += W_TRI * (g.ownedTris(0) - g.ownedTris(1));
    v += wUnit * (g.totalUnits(0) - g.totalUnits(1));
    int own[NODE_COUNT];
    int houses = 0;
    for (int i = 0; i < g.n; i++) {
        own[i] = g.nodeOwner(i);
        if (own[i] == 0) houses++; else if (own[i] == 1) houses--;
    }
    v += wHouse * houses;
    for (auto &t : g.tri) {
        int c[3] = {t.a, t.b, t.c};
        if (t.owner != 0 && t.can[0]) { int k = 0; for (int x : c) k += own[x] == 0; v += wCorner * k * k; }
        if (t.owner != 1 && t.can[1]) { int k = 0; for (int x : c) k += own[x] == 1; v -= W_OPP * W_CORNER * k * k; }
    }
    if (DEFENCE) {
        uint64_t nbm[NODE_COUNT];
        for (int v = 0; v < g.n; v++) { nbm[v] = 0; for (int w : g.nb[v]) nbm[v] |= 1ULL << w; }
        return v - wThreat * threatenedUnits(g.units[0], g.units[1], nbm, g.n);
    }
    // my units that one more opponent step could surround: every neighbour already held by the opponent or empty and next to them
    for (int h = 0; h < g.n; h++) {
        if (g.units[0][h] == 0 || g.nb[h].empty()) continue;
        bool exposed = true;
        for (int w : g.nb[h]) {
            if (g.units[1][w] > g.units[0][w]) continue;
            bool reachable = g.units[0][w] == 0 && g.units[1][w] == 0;
            if (reachable) { reachable = false; for (int z : g.nb[w]) if (g.units[1][z] > 0) reachable = true; }
            if (!reachable) { exposed = false; break; }
        }
        if (exposed) v -= W_RISK * g.units[0][h];
    }
    return v;
}

// kind 0: unit (opts = destination house), 1: triangle
// (opts: -1 none, c spawn on c, 1000+t attack t, 20000+100*c+x add path c-x, 30000+100*c+x remove path c-x)
struct Var { int kind; int house; int tri; vector<int> opts; int cur; };

static vector<Game::Task> build(const vector<Var> &vars) {
    vector<Game::Task> tasks;
    map<pair<int, int>, int> mv;
    for (auto &v : vars) {
        int o = v.opts[v.cur];
        if (v.kind == 0) { if (o != v.house) mv[{v.house, o}]++; continue; }
        if (o == -1) continue;
        auto &t = base.tri[v.tri];
        Game::Task k; k.player = 0;
        if (o < 1000) {
            int others[2], m = 0;
            for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;
            k.type = 2; k.a = o; k.b = others[0]; k.c = others[1];
        } else if (o < 20000) { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = o - 1000; }
        else {
            int from = (o % 10000) / 100, others[2], m = 0;
            for (int c : {t.a, t.b, t.c}) if (c != from) others[m++] = c;
            k.type = o < 30000 ? 3 : 4; k.a = from; k.b = others[0]; k.c = others[1]; k.d = o % 100;
            if (k.type == 3) k.cost = base.dist2(k.a, k.d);
        }
        tasks.push_back(k);
    }
    for (auto &m : mv) { Game::Task k; k.type = 1; k.player = 0; k.a = m.first.first; k.b = m.first.second; k.d = m.second; tasks.push_back(k); }
    return tasks;
}

static string toCommands(const vector<Game::Task> &tasks) {
    string out;
    for (auto &k : tasks) {
        if (!out.empty()) out += ";";
        if (k.type == 1) out += "MOVE " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.d);
        else if (k.type == 2) out += "SPAWN " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c);
        else if (k.type == 0) out += "ATTACK " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
        else out += string(k.type == 3 ? "ADD_PATH " : "REMOVE_PATH ") + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
    }
    return out.empty() ? "WAIT" : out;
}


// ---- fast turn simulation for the search: MOVE, SPAWN and ATTACK on a graph that stays fixed during the turn.
// Same rules as Game::runTasks + finalizeTurn + evaluate (checked with FASTCHECK=1); path commands use the full engine.
static const int MAXT = 160;
struct FastStatic {
    int n, T;
    uint64_t nbm[NODE_COUNT];
    signed char hop[NODE_COUNT][NODE_COUNT];  // next house from a toward b (referee rule), -1 if none
    int tc[MAXT][3];
    uint64_t tnb[MAXT];                        // houses adjacent to a corner (attack targets)
    vector<short> idx;                         // sorted corners a*2500+b*50+c -> triangle index
    int triOf(int a, int b, int c) const {
        if (a > b) swap(a, b); if (b > c) swap(b, c); if (a > b) swap(a, b);
        return idx[a * 2500 + b * 50 + c];
    }
};
static FastStatic FS;
struct FastState {
    int units[2][NODE_COUNT], rem[2][NODE_COUNT];
    signed char owner[MAXT], init[MAXT];
    bool can[2][MAXT];
    int score[2];
    bool killed;
};
static FastState FB;  // the current turn's state

static bool fastSetup() {
    const Game &g = base;
    if ((int)g.tri.size() > MAXT) return false;
    FS.n = g.n; FS.T = g.tri.size();
    FS.idx.assign(50 * 2500, -1);
    for (int v = 0; v < g.n; v++) { FS.nbm[v] = 0; for (int w : g.nb[v]) FS.nbm[v] |= 1ULL << w; }
    for (int b = 0; b < g.n; b++) {
        auto d = g.bfs(b);
        for (int a = 0; a < g.n; a++) {
            FS.hop[a][b] = -1;
            for (int nx : g.nb[a]) if (d[nx] < d[a]) { FS.hop[a][b] = nx; break; }
        }
    }
    for (int t = 0; t < FS.T; t++) {
        auto &tr = g.tri[t];
        FS.tc[t][0] = tr.a; FS.tc[t][1] = tr.b; FS.tc[t][2] = tr.c;
        FS.tnb[t] = FS.nbm[tr.a] | FS.nbm[tr.b] | FS.nbm[tr.c];
        int k[3] = {tr.a, tr.b, tr.c}; sort(k, k + 3);
        FS.idx[k[0] * 2500 + k[1] * 50 + k[2]] = t;
        FB.owner[t] = tr.owner; FB.init[t] = tr.initialOwner; FB.can[0][t] = tr.can[0]; FB.can[1][t] = tr.can[1];
    }
    memcpy(FB.units, g.units, sizeof FB.units);
    memcpy(FB.rem, g.rem, sizeof FB.rem);
    FB.score[0] = g.score[0]; FB.score[1] = g.score[1];
    FB.killed = g.killedSurrounded;
    return true;
}

struct FTask { int type, player, a, b, c, d, tri; };
static inline bool fCanUse(const FastState &s, int t, int p, int u) {
    return s.owner[t] == p && s.init[t] == p && s.rem[p][FS.tc[t][0]] >= u && s.rem[p][FS.tc[t][1]] >= u && s.rem[p][FS.tc[t][2]] >= u;
}
static inline bool fStrict(const FastState &s, const FTask &t) {
    if (t.type == 1) return t.a != t.b && s.rem[t.player][t.a] > 0;
    if (t.tri < 0) return false;
    if (t.type == 2) return fCanUse(s, t.tri, t.player, 0);
    return fCanUse(s, t.tri, t.player, 1) && (FS.tnb[t.tri] >> t.d & 1);
}
static inline void fUse(FastState &s, int t, int u) {
    int p = s.owner[t];
    for (int k = 0; k < 3; k++) { int v = FS.tc[t][k]; int take = min(u, s.units[p][v]); s.units[p][v] -= take; s.rem[p][v] -= take; }
    s.can[p][t] = false; s.owner[t] = -1;
}
static inline void fApply(FastState &s, const FTask &t) {
    int p = t.player;
    if (t.type == 1) {
        int amount = min(t.d, s.rem[p][t.a]);
        if (amount <= 0) return;
        int nx = FS.hop[t.a][t.b];
        if (nx < 0) return;
        s.units[p][t.a] -= amount; s.rem[p][t.a] -= amount; s.units[p][nx] += amount;
    } else if (t.type == 2) {
        fUse(s, t.tri, 0); s.units[p][t.a]++;
    } else {
        fUse(s, t.tri, 1); s.units[1 - p][t.d] = 0; s.rem[1 - p][t.d] = 0;
    }
}
static void fRun(FastState &s, vector<FTask> tasks) {
    vector<FTask> keep, group, rest, toApply, leftover;
    while (true) {
        keep.clear();
        for (auto &t : tasks) if (fStrict(s, t)) keep.push_back(t);
        if (keep.empty()) return;
        int prio = 99;
        for (auto &t : keep) prio = min(prio, t.type);
        group.clear(); rest.clear();
        for (auto &t : keep) (t.type == prio ? group : rest).push_back(t);
        s.killed = false;
        toApply.clear(); leftover.clear();
        for (int p = 0; p < 2; p++) {
            bool stop = false;
            for (auto &t : group) {
                if (t.player != p) continue;
                if (stop) { leftover.push_back(t); continue; }
                if (!fStrict(s, t)) continue;
                toApply.push_back(t);
                if (prio == 0) stop = true;
            }
        }
        for (auto &t : toApply) {
            if (prio != 0 && !fStrict(s, t)) continue;
            fApply(s, t);
        }
        tasks = rest;
        tasks.insert(tasks.end(), leftover.begin(), leftover.end());
    }
}
static inline uint64_t advMask(const FastState &s, int i) {
    uint64_t m = 0;
    for (int v = 0; v < FS.n; v++) if (s.units[i][v] > s.units[1 - i][v]) m |= 1ULL << v;
    return m;
}
static inline int fOwner(const FastState &s, int v, uint64_t a0, uint64_t a1) {
    uint64_t nb = FS.nbm[v];
    if (nb) { if ((nb & ~a0) == 0) return 0; if ((nb & ~a1) == 0) return 1; }
    if (s.units[0][v] > s.units[1][v]) return 0;
    if (s.units[1][v] > s.units[0][v]) return 1;
    return -1;
}
static bool fFinalize(FastState &s) {
    memcpy(s.rem, s.units, sizeof s.units);
    for (int t = 0; t < FS.T; t++) for (int i = 0; i < 2; i++) {
        if (s.owner[t] != -1) s.can[i][t] = s.owner[t] != i;
        else s.can[i][t] = s.can[i][t] || (s.units[i][FS.tc[t][0]] == 0 && s.units[i][FS.tc[t][1]] == 0 && s.units[i][FS.tc[t][2]] == 0);
    }
    if (!s.killed) {  // surround kills, once per turn
        s.killed = true;
        uint64_t a[2] = {advMask(s, 0), advMask(s, 1)};
        bool any = false;
        for (int i = 0; i < 2; i++) for (int v = 0; v < FS.n; v++)
            if (s.units[i][v] > 0 && FS.nbm[v] && (FS.nbm[v] & ~a[1 - i]) == 0) { s.units[i][v] = 0; any = true; }
        if (any) return true;
    }
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[NODE_COUNT];
    for (int v = 0; v < FS.n; v++) own[v] = fOwner(s, v, a0, a1);
    bool any = false;
    for (int t = 0; t < FS.T; t++) {
        int old = s.owner[t];
        for (int p = 0; p < 2; p++)
            if (s.can[p][t] && own[FS.tc[t][0]] == p && own[FS.tc[t][1]] == p && own[FS.tc[t][2]] == p) s.owner[t] = p;
        if (s.owner[t] != old) any = true;
    }
    if (any) return true;
    for (int t = 0; t < FS.T; t++) { if (s.owner[t] != -1) s.score[s.owner[t]]++; s.init[t] = s.owner[t]; }
    return false;
}
static double fEvaluate(const FastState &s) {
    int tris[2] = {0, 0}, units[2] = {0, 0};
    for (int t = 0; t < FS.T; t++) if (s.owner[t] != -1) tris[s.owner[t]]++;
    for (int v = 0; v < FS.n; v++) { units[0] += s.units[0][v]; units[1] += s.units[1][v]; }
    double v = W_SCORE * (s.score[0] - s.score[1]) + W_TRI * (tris[0] - tris[1]) + wUnit * (units[0] - units[1]);
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[NODE_COUNT], houses = 0;
    uint64_t present1 = 0, empty = 0;
    for (int h = 0; h < FS.n; h++) {
        own[h] = fOwner(s, h, a0, a1);
        houses += own[h] == 0 ? 1 : own[h] == 1 ? -1 : 0;
        if (s.units[1][h] > 0) present1 |= 1ULL << h;
        if (s.units[0][h] == 0 && s.units[1][h] == 0) empty |= 1ULL << h;
    }
    v += wHouse * houses;
    for (int t = 0; t < FS.T; t++) {
        const int *c = FS.tc[t];
        if (s.owner[t] != 0 && s.can[0][t]) { int k = (own[c[0]] == 0) + (own[c[1]] == 0) + (own[c[2]] == 0); v += wCorner * k * k; }
        if (s.owner[t] != 1 && s.can[1][t]) { int k = (own[c[0]] == 1) + (own[c[1]] == 1) + (own[c[2]] == 1); v -= W_OPP * W_CORNER * k * k; }
    }
    if (DEFENCE) return v - wThreat * threatenedUnits(s.units[0], s.units[1], FS.nbm, FS.n);
    // exposed: every neighbour is opponent-held, or empty and next to an opponent unit
    uint64_t reach = 0;
    for (int w = 0; w < FS.n; w++) if ((empty >> w & 1) && (FS.nbm[w] & present1)) reach |= 1ULL << w;
    for (int h = 0; h < FS.n; h++)
        if (s.units[0][h] > 0 && FS.nbm[h] && (FS.nbm[h] & ~(a1 | reach)) == 0) v -= W_RISK * s.units[0][h];
    return v;
}
static vector<FTask> toFast(const vector<Game::Task> &tasks) {
    vector<FTask> r;
    r.reserve(tasks.size());
    for (auto &t : tasks) {
        FTask f{t.type, t.player, t.a, t.b, t.c, t.d, -1};
        if (t.type == 0 || t.type == 2) f.tri = FS.triOf(t.a, t.b, t.c);
        r.push_back(f);
    }
    return r;
}

static bool readTurn(string &text, int n) {
    text.clear();
    string line;
    auto take = [&]() { if (!getline(cin, line)) return false; text += line + "\n"; return true; };
    if (!take()) return false;
    for (int i = 0; i < n; i++) take();
    take(); int pc = stoi(line); for (int i = 0; i < pc; i++) take();
    take(); int tc = stoi(line); for (int i = 0; i < tc; i++) take();
    take(); int lc = stoi(line); for (int i = 0; i < lc; i++) take();
    return true;
}

static void parseState(const string &text) {
    istringstream in(text);
    int n = base.n;
    in >> base.score[0] >> base.score[1];
    for (int i = 0; i < n; i++) { int id; in >> id; in >> base.units[0][id] >> base.units[1][id]; base.nb[id].clear(); }
    memcpy(base.rem, base.units, sizeof base.units);
    int pc; in >> pc;
    for (int i = 0; i < pc; i++) { int a, b; in >> a >> b; base.nb[a].push_back(b); base.nb[b].push_back(a); }
    for (int i = 0; i < n; i++) sort(base.nb[i].begin(), base.nb[i].end());
    int tc; in >> tc;
    base.tri.assign(tc, Tri());
    for (auto &t : base.tri) {
        int o, mc, oc; in >> t.a >> t.b >> t.c >> o >> mc >> oc;
        t.owner = o; t.can[0] = mc; t.can[1] = oc; t.initialOwner = o;
    }
    int lc; in >> lc;
    linkable.assign(lc, {0, 0});
    for (auto &l : linkable) in >> l.first >> l.second;
    if (lc > 0) pathsOn = true;
    base.killedSurrounded = false;
}

static void run() {
    string line;
    getline(cin, line);
    int n = stoi(line);
    string init = line + "\n";
    base.n = n;
    for (int i = 0; i < n; i++) {
        getline(cin, line); init += line + "\n";
        istringstream ls(line); int id; ls >> id; ls >> base.X[id] >> base.Y[id];
    }
    { istringstream in(init); boss::bossInit(in); }
    mt19937 rng(7);
    string text;
    for (int turn = 1; readTurn(text, n); turn++) {
        auto t0 = chrono::steady_clock::now();
        parseState(text);
        bool early = EXPAND && turn <= EXPAND_TURNS;
        wHouse = W_HOUSE + (early ? EXPAND_HOUSE : 0);
        wCorner = W_CORNER * (early ? EXPAND_CORNER : 1);
        double unitScale = ENDGAME ? min(1.0, (201.0 - turn) / ENDGAME_TURNS) : 1.0;
        wUnit = W_UNIT * unitScale;
        wThreat = W_THREAT * unitScale;
        string mine;
        { istringstream in(text); mine = boss::bossTurn(in, turn); }
        double msMine = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
        if (!SEARCH) { cout << mine << endl; continue; }

        // predicted opponent move: the same logic from their side
        vector<Game::Task> oppTasks;
        if (OPP_MODEL) {
            istringstream in(base.input(1, false, false));
            string oppLine = boss::bossTurn(in, turn), err;
            base.parse(1, oppLine, oppTasks, err);
        }
        double msOpp = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() - msMine;

        // variables: one per unit, one per usable owned triangle; initialised from the bot3 plan
        vector<Var> vars;
        vector<int> firstVar(n, -1);
        for (int h = 0; h < n; h++) for (int u = 0; u < base.units[0][h]; u++) {
            Var v; v.kind = 0; v.house = h; v.tri = -1; v.opts.push_back(h); v.cur = 0;
            for (int w : base.nb[h]) v.opts.push_back(w);
            if (firstVar[h] < 0) firstVar[h] = vars.size();
            vars.push_back(v);
        }
        map<array<int, 3>, int> triVar;
        for (int ti = 0; ti < (int)base.tri.size(); ti++) {
            auto &t = base.tri[ti];
            if (!base.canUse(t, 0, 0)) continue;
            Var v; v.kind = 1; v.house = -1; v.tri = ti; v.opts.push_back(-1); v.cur = 0;
            for (int c : {t.a, t.b, t.c}) v.opts.push_back(c);
            if (base.canUse(t, 0, 1) && LEAGUE >= 2) {
                set<int> targets;
                for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (base.units[1][w] > 0) targets.insert(w);
                for (int c : {t.a, t.b, t.c}) if (base.units[1][c] > 0) targets.insert(c);
                for (int w : targets) v.opts.push_back(1000 + w);
            }
            if (PATHS && pathsOn && base.canUse(t, 0, 1)) {
                vector<pair<int, int>> adds;  // (length², option), shortest first
                for (auto &l : linkable) for (int c : {t.a, t.b, t.c}) {
                    int x = l.first == c ? l.second : l.second == c ? l.first : -1;
                    if (x >= 0) adds.push_back({base.dist2(c, x), 20000 + 100 * c + x});
                }
                sort(adds.begin(), adds.end());
                for (int i = 0; i < (int)adds.size() && i < PATH_OPTS; i++) v.opts.push_back(adds[i].second);
                for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (!base.triHasNode(t, w)) v.opts.push_back(30000 + 100 * c + w);
            }
            array<int, 3> key = {t.a, t.b, t.c}; sort(key.begin(), key.end());
            triVar[key] = vars.size();
            vars.push_back(v);
        }
        {
            vector<int> nextUnit(firstVar);
            stringstream ss(mine); string cmd;
            while (getline(ss, cmd, ';')) {
                istringstream cs(cmd); string k; cs >> k;
                if (k == "MOVE") {
                    int a, b, amt; cs >> a >> b >> amt;
                    for (int r = 0; r < amt && nextUnit[a] >= 0 && nextUnit[a] < (int)vars.size() && vars[nextUnit[a]].kind == 0 && vars[nextUnit[a]].house == a; r++) {
                        auto &v = vars[nextUnit[a]++];
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == b) v.cur = o;
                    }
                } else if (k == "SPAWN" || k == "ATTACK") {
                    int a, b, c, d = -1; cs >> a >> b >> c; if (k == "ATTACK") cs >> d;
                    array<int, 3> key = {a, b, c}; sort(key.begin(), key.end());
                    if (!triVar.count(key)) continue;
                    auto &v = vars[triVar[key]];
                    int want = k == "SPAWN" ? a : 1000 + d;
                    for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) v.cur = o;
                }
            }
        }

        if (getenv("DEBUGFILE")) {
            static FILE *df = fopen(getenv("DEBUGFILE"), "w");
            int pathOpts = 0, triVars = 0;
            for (auto &v : vars) if (v.kind == 1) { triVars++; for (int o : v.opts) pathOpts += o >= 20000; }
            fprintf(df, "turn %d linkable %zu pathsOn %d triVars %d pathOpts %d\n", turn, linkable.size(), (int)pathsOn, triVars, pathOpts);
            fflush(df);
        }
        int evals = 0;
        bool fastOk = FAST && fastSetup();
        vector<FTask> oppFast = fastOk ? toFast(oppTasks) : vector<FTask>();
        auto slowScore = [&](const vector<Game::Task> &mineTasks) {
            Game g = base;
            vector<Game::Task> tasks = mineTasks;
            tasks.insert(tasks.end(), oppTasks.begin(), oppTasks.end());
            g.runTasks(tasks);
            while (g.finalizeTurn()) {}
            return evaluate(g);
        };
        auto score = [&]() {
            evals++;
            vector<Game::Task> mineTasks = build(vars);
            bool paths = false;
            for (auto &t : mineTasks) paths |= t.type >= 3;
            if (!fastOk || paths) return slowScore(mineTasks);
            FastState st = FB;
            vector<FTask> all = toFast(mineTasks);
            all.insert(all.end(), oppFast.begin(), oppFast.end());
            fRun(st, all);
            while (fFinalize(st)) {}
            double v = fEvaluate(st);
            if (FASTCHECK) {
                double ref = slowScore(mineTasks);
                if (fabs(ref - v) > 1e-6) { static int bad = 0; if (bad++ < 20) cerr << "FASTCHECK mismatch turn " << turn << " fast " << v << " engine " << ref << endl; }
            }
            return v;
        };
        double best = score();
        double budget = (turn == 1 ? 500 : BUDGET_MS) / SPEEDUP;
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool timeUp = false;
        auto elapsed = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count(); };
        auto climb = [&](double &cur) {  // first-improvement passes over all variables until no change or time is up
            bool improved = true;
            while (improved && !timeUp) {
                improved = false;
                shuffle(order.begin(), order.end(), rng);
                for (int i : order) {
                    if (elapsed() > budget) { timeUp = true; break; }
                    int keep = vars[i].cur, bestOpt = keep;
                    double bv = cur;
                    for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                        if (o == keep) continue;
                        vars[i].cur = o;
                        double v = score();
                        if (v > bv + MARGIN) { bv = v; bestOpt = o; }
                    }
                    vars[i].cur = bestOpt;
                    if (bestOpt != keep) { cur = bv; improved = true; }
                }
            }
        };
        climb(best);
        // kill moves: per enemy stack, the unit reassignments that give us the majority on every neighbouring house
        auto genKills = [&]() {
            vector<vector<pair<int, int>>> macros;  // (var, option) assignments
            int after[NODE_COUNT] = {};
            for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
            for (int e = 0; e < n; e++) {
                if (base.units[1][e] == 0 || base.nb[e].empty()) continue;
                vector<pair<int, int>> m;
                vector<char> used(vars.size(), 0);
                bool ok = true;
                for (int w : base.nb[e]) {
                    int deficit = base.units[1][w] + 1 - after[w];
                    for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                        auto &v = vars[i];
                        if (v.kind != 0 || used[i] || v.opts[v.cur] == w) continue;
                        int d = v.opts[v.cur];
                        bool needed = false;  // don't pull a unit off another neighbour of e
                        for (int x : base.nb[e]) needed |= d == x;
                        if (needed) continue;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); used[i] = 1; deficit--; break; }
                    }
                    if (deficit > 0) { ok = false; break; }
                }
                if (ok && !m.empty()) macros.push_back(m);
            }
            return macros;
        };
        // defence moves: for my stacks the opponent could surround next turn, step the stack to each neighbouring house,
        // or send other units to a neighbouring house so the opponent cannot take it
        auto genDefence = [&]() {
            vector<vector<pair<int, int>>> macros;
            int after[NODE_COUNT] = {};
            for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
            uint64_t nbm[NODE_COUNT];
            for (int x = 0; x < n; x++) { nbm[x] = 0; for (int w : base.nb[x]) nbm[x] |= 1ULL << w; }
            const int *u1 = base.units[1];
            for (int h = 0; h < n; h++) {
                if (after[h] == 0 || base.nb[h].empty()) continue;
                int one[NODE_COUNT] = {};  // threat check for this stack only
                one[h] = after[h];
                for (int w : base.nb[h]) one[w] = after[w];
                if (threatenedUnits(one, u1, nbm, n) == 0) continue;
                for (int x : base.nb[h]) {  // escape to x
                    vector<pair<int, int>> m;
                    for (size_t i = 0; i < vars.size(); i++) {
                        auto &v = vars[i];
                        if (v.kind != 0 || v.opts[v.cur] != h) continue;
                        int want = v.house == h ? x : v.house;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) { m.push_back({(int)i, o}); break; }
                    }
                    if (!m.empty()) macros.push_back(m);
                }
                for (int w : base.nb[h]) {  // reinforce w
                    int avail = 0;
                    for (int z : base.nb[w]) if (z != h) avail += u1[z];
                    int deficit = u1[w] + avail + 1 - after[w];
                    if (deficit <= 0) continue;
                    vector<pair<int, int>> m;
                    for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                        auto &v = vars[i];
                        int d = v.opts[v.cur];
                        if (v.kind != 0 || d == w || d == h) continue;
                        bool guard = false;
                        for (int x : base.nb[h]) guard |= d == x;
                        if (guard) continue;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); deficit--; break; }
                    }
                    if (deficit == 0) macros.push_back(m);
                }
            }
            return macros;
        };
        auto genMacros = [&]() {
            vector<vector<pair<int, int>>> all;
            if (KILLS) all = genKills();
            if (DEFENCE) { auto d = genDefence(); all.insert(all.end(), d.begin(), d.end()); }
            return all;
        };
        if (KILLS || DEFENCE) {
            for (auto &m : genMacros()) {
                if (elapsed() > budget) { timeUp = true; break; }
                vector<int> saved(vars.size());
                for (size_t i = 0; i < vars.size(); i++) saved[i] = vars[i].cur;
                for (auto &a : m) vars[a.first].cur = a.second;
                double v = score();
                if (v > best + MARGIN) { best = v; climb(best); }
                else for (size_t i = 0; i < vars.size(); i++) vars[i].cur = saved[i];
            }
        }
        if (ILS && !vars.empty()) {
            vector<int> bestCur(vars.size());
            for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur;
            while (!timeUp && elapsed() < budget) {
                vector<vector<pair<int, int>>> macros;
                if ((KILLS || DEFENCE) && rng() % 2) macros = genMacros();
                if (!macros.empty()) for (auto &a : macros[rng() % macros.size()]) vars[a.first].cur = a.second;
                else for (int k = 0; k < KICK; k++) { auto &v = vars[rng() % vars.size()]; v.cur = rng() % v.opts.size(); }
                double cur = score();
                climb(cur);
                if (cur > best + MARGIN) { best = cur; for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur; }
                for (size_t i = 0; i < vars.size(); i++) vars[i].cur = bestCur[i];
            }
        }
        cout << toCommands(build(vars)) << endl;
#ifdef CG_DEBUG
        double msAll = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
        cerr << "evals " << evals << " vars " << vars.size() << " ms " << msAll << " mine " << msMine << " opp " << msOpp << " search " << msAll - msMine - msOpp << endl;
#endif
    }
}
}  // namespace planner

int main() { planner::run(); }
