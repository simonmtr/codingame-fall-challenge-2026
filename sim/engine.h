#pragma once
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
    int league = LEAGUE;  // per game, so one process can run games of different leagues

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
                if (t.type == 0 && league < 2) continue;
                if (t.type >= 3 && league < 3) continue;
            }
            if (!canApplyStrict(t)) continue;
            out.push_back(t);
        }
        return true;
    }
    void runTasks(vector<Task> tasks) {
        killedSurrounded = false;  // the referee resets this every turn (applyActions runs every frame), even without tasks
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

