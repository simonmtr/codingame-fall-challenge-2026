// frozen copy of arena strategy v4r-mix-all (bots/v4r.cpp, version 8fd3ad7df3ca)
// v4r: v3 with our ladder bot's growth loop (bots/growth.h) as the base plan for both players (S_REFGROWTH), the
// v3 engine search refining it, and v3's strategy flags available (the 15 newer ones off by default, as v3-base).
//
// Turn: 1. base plan (heuristic strategy modules, each switched by an S_* flag) for both players, 2. local search
// that mutates our plan and scores it by playing the turn (plus ROLLOUT turns of base plans) in the replay-verified
// engine, 3. print the best plan. Runs online (stdin/stdout), as an arena plugin and in the batch engine (bots/api.h).
// stdout carries game commands only (opponents see it in replays).
// Interface between a bot and the two ways it runs:
// - online: a normal program on stdin/stdout (CodinGame, the arena, sim/sim). Search budget = wall time.
// - plugin: a shared library the arena loads (PLUGIN defined); same budget rules as batch.
// - batch:  compiled into batch/batch.cpp with BATCH defined; many games run in threads of one process, no I/O,
//           search budget = a fixed number of iterations (ITERS), so every game is reproducible from its seed.
// A bot is a class derived from BotBase, with all its state in members (no globals: games run in parallel), its
// parameters read through a ParamGet (environment online, a parameter map in batch), and one BOT_MAIN line.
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
// bot9: our ladder bot's turn logic (bot3 growth loop + bot5 engine search with kills, defence and endgame weights), as a
// class with per-instance state so it runs in the arena and batch engine. Generated from bot5.cpp by
// tools/gen/bot9_header.py; do not edit by hand, regenerate.
// Use: bot9::B9 b; b.speedup = 7; (or b.evalLimit = N); string cmds = b.turnStep(in);  // in: referee input stream
// growth: the growth loop of our ladder bot (bot3 logic with GROWTH on, as in bot9 / ref-ladder's base plan), as a
// class with per-instance state so it can run in the arena and batch engine (many games per process).
// Generated from bot3.cpp by a script (wrap the mutable globals in struct Planner); do not edit by hand, regenerate.
// Use: Planner pl; pl.init(<initial input>); string cmds = pl.turn(<one turn of input, any player's view>, turn);
// growthTasks() turns those commands into engine tasks for the given player.
#include <queue>

namespace growth {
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
#define BOT3_GROWTH_DEFAULT 1
#endif
// growth: GROWTH_SPAWN spawns on the corner nearest the next capturable corner (the new unit moves next turn);
// GROWTH_MULTI plans complete captures (all three corners) for as many triangles as the free units allow, not just one
static const int GROWTH_SPAWN = envd("GROWTH_SPAWN", BOT3_GROWTH_DEFAULT), GROWTH_MULTI = envd("GROWTH_MULTI", BOT3_GROWTH_DEFAULT);
#ifndef BOT3_TARGET_DEFAULT
#define BOT3_TARGET_DEFAULT 0
#endif
// TARGET 1: plan a target state each turn instead of one capture: choose triangles greedily by triangles per unit per
// turn of travel (shared corners are only paid once), then assign units to the corner slots with the Hungarian method
static const int TARGET = envd("TARGET", BOT3_TARGET_DEFAULT), TARGET_AVOID = envd("TARGET_AVOID", 1), TARGET_METRIC = envd("TARGET_METRIC", 0);  // METRIC 1: closest triangle first  // AVOID: no slots on corners of used triangles
static int MUTATIONS = 10000;  // drift steps of the plan; bot_v2_bossplan lowers it deeper in its tree
static const int GOALS = envd("GOALS", BOT3_GOALS_DEFAULT), GOAL_ENEMY = envd("GOAL_ENEMY", 1), GOAL_STRICT = envd("GOAL_STRICT", 0);  // strict acceptance lost 44% in the simulator

struct Node { int id, x, y; vector<int> nb; int my = 0, opp = 0; int dist[50]; };
struct Tri { int c[3]; int owner; bool meCan, oppCan; };
struct Planner {
vector<Node> nodes;
vector<int> distSig;  // paths of the last distance computation
mt19937 rng{0};
int rnd(int n) { return rng() % n; }

bool ccw(const Node &a, const Node &b, const Node &c) { return (c.y - a.y) * (b.x - a.x) > (b.y - a.y) * (c.x - a.x); }
bool isCrossing(int a1, int b1, int a2, int b2) {
    int s[4] = {a1, b1, a2, b2};
    sort(s, s + 4);
    if (unique(s, s + 4) - s < 4) return false;
    auto &A = nodes[a1], &B = nodes[b1], &C = nodes[a2], &D = nodes[b2];
    return ccw(A, C, D) != ccw(B, C, D) && ccw(A, B, A) != ccw(A, B, D);
}
bool canConnect(int a, int to) {
    double dx = nodes[a].x - nodes[to].x, dy = nodes[a].y - nodes[to].y;
    if (sqrt(dx * dx + dy * dy) > 400) return false;
    for (auto &n2a : nodes) for (int n2b : n2a.nb) if (isCrossing(a, to, n2a.id, n2b)) return false;
    return true;
}
string move(int from, int target) {
    if (from == target) return "";
    int best = -1;
    for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
    return "MOVE " + to_string(from) + " " + to_string(best) + " 1";
}
double score(const vector<Tri> &tris, const vector<int> &moveTo) {
    double r = 0; int cnt[50] = {};
    for (int t : moveTo) cnt[t]++;
    for (auto &t : tris) {
        if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) r++;
        else if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) r += 0.5;
    }
    return r;
}

int n;

// Greedy formation: choose houses S to hold so that S plus the houses whose neighbours are all in S cover as many
// triangle corners as possible (sum of covered corners squared per triangle), per walking distance of the units.
// Assigns idle units (targets == -1) to the chosen houses.
// minimum-cost assignment of rows to distinct columns (rows <= cols), cost[r][c]; returns the column of each row
vector<int> hungarian(const vector<vector<int>> &cost) {
    int R = cost.size(), C = R ? cost[0].size() : 0;
    const int INF = 1 << 29;
    vector<int> u(R + 1), v(C + 1), p(C + 1), way(C + 1);
    for (int i = 1; i <= R; i++) {
        p[0] = i;
        int j0 = 0;
        vector<int> minv(C + 1, INF);
        vector<char> used(C + 1, 0);
        do {
            used[j0] = 1;
            int i0 = p[j0], delta = INF, j1 = 0;
            for (int j = 1; j <= C; j++) if (!used[j]) {
                int cur = cost[i0 - 1][j - 1] - u[i0] - v[j];
                if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
                if (minv[j] < delta) { delta = minv[j]; j1 = j; }
            }
            for (int j = 0; j <= C; j++) if (used[j]) { u[p[j]] += delta; v[j] -= delta; } else minv[j] -= delta;
            j0 = j1;
        } while (p[j0] != 0);
        do { int j1 = way[j0]; p[j0] = p[j1]; j0 = j1; } while (j0);
    }
    vector<int> col(R, -1);
    for (int j = 1; j <= C; j++) if (p[j]) col[p[j] - 1] = j - 1;
    return col;
}

// Target state: which triangles to complete with the units in `cells`, then the best unit for every corner slot.
// Appends one (unit house, slot house) pair per assigned unit to moveFrom / moveTo.
void targetPlan(const vector<Tri> &tris, const vector<int> &cells, vector<int> &moveFrom, vector<int> &moveTo) {
    int N = cells.size();
    if (N == 0) return;
    vector<int> slots(n, 0);  // units planned per house
    vector<char> chosen(tris.size(), 0);
    auto needAt = [&](int h) { return max(1, nodes[h].opp + 1); };
    auto nearest = [&](int h) { int d = 1000; for (int c : cells) d = min(d, nodes[h].dist[c]); return d; };
    vector<char> blocked(n, 0);  // corners of triangles I used and cannot recapture until their corners are empty
    if (TARGET_AVOID) for (auto &t : tris) if (t.owner != 0 && !t.meCan) for (int c : t.c) blocked[c] = 1;
    int budget = N;
    while (budget > 0) {
        int bi = -1, bneed = 0; double bgain = 0;
        for (size_t t = 0; t < tris.size(); t++) {
            if (chosen[t] || tris[t].owner == 0 || !tris[t].meCan) continue;
            int need = 0, tmax = 0;
            bool bad = false;
            for (int c : tris[t].c) { bad |= blocked[c] != 0; if (slots[c] == 0) { need += needAt(c); tmax = max(tmax, nearest(c)); } }
            if (bad) continue;
            if (need > budget || tmax >= 1000) continue;
            double gain = TARGET_METRIC ? 1.0 / (1 + tmax) - 1e-3 * need : 1.0 / ((1 + tmax) * max(0.5, (double)need));
            if (gain > bgain) { bgain = gain; bi = t; bneed = need; }
        }
        if (bi < 0) break;
        chosen[bi] = 1;
        for (int c : tris[bi].c) if (slots[c] == 0) slots[c] = needAt(c);
        budget -= bneed;
    }
    vector<int> slotHouse;
    for (int h = 0; h < n; h++) for (int k = 0; k < slots[h]; k++) slotHouse.push_back(h);
    if (slotHouse.empty()) return;
    vector<vector<int>> cost(slotHouse.size(), vector<int>(N));
    for (size_t r = 0; r < slotHouse.size(); r++) for (int c = 0; c < N; c++) cost[r][c] = min(nodes[slotHouse[r]].dist[cells[c]], 1000);
    vector<int> col = hungarian(cost);
    for (size_t r = 0; r < slotHouse.size(); r++) if (col[r] >= 0) { moveFrom.push_back(cells[col[r]]); moveTo.push_back(slotHouse[r]); }
}

void formation(const vector<Tri> &tris, const vector<int> &cells, vector<int> &targets, const vector<char> &mustLeave) {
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

void bossInit(istream &cin) {
    cin >> n;
    nodes.resize(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; nodes[id].id = id; cin >> nodes[id].x >> nodes[id].y; }
}
// one turn of the boss-derived logic: parses one turn of input from `cin`, returns the command line ("" at end of input)
string bossTurn(istream &cin, int turn) {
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
        {  // hop distances only when the paths changed (speed; same result)
            vector<int> sig; for (auto &nd : nodes) { sig.push_back(-1); sig.insert(sig.end(), nd.nb.begin(), nd.nb.end()); }
            if (sig != distSig) {
                distSig.swap(sig);
                int q[64];
                for (auto &nd : nodes) {
                    for (int i = 0; i < 50; i++) nd.dist[i] = 1000;
                    int qh = 0, qt = 0; q[qt++] = nd.id; nd.dist[nd.id] = 0;
                    while (qh < qt) { int c = q[qh++]; for (int v : nodes[c].nb) if (nd.dist[v] == 1000) { nd.dist[v] = nd.dist[c] + 1; q[qt++] = v; } }
                }
            }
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
        if (TARGET) targetPlan(tris, cells, moveFrom, moveTo);
        else if (cells.size() >= 3) {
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
        if (GROWTH_MULTI && !TARGET && !moveFrom.empty()) {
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
        {  // incremental score(): only triangles at the changed houses (speed; exact, same decisions)
            int cnt[50] = {};
            for (int t : targets) cnt[t]++;
            static thread_local vector<int> triAt[50];
            for (int h = 0; h < 50; h++) triAt[h].clear();
            for (int i = 0; i < (int)tris.size(); i++) for (int c : tris[i].c) triAt[c].push_back(i);
            auto val = [&](const Tri &t) -> double {
                if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) return 1;
                if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) return 0.5;
                return 0;
            };
            int touched[64], nt;
            for (int mut = 0; mut < MUTATIONS && !targets.empty(); mut++) {
                int idx = rnd(targets.size());
                int backup = targets[idx];
                auto &nb = nodes[cells[idx]].nb;
                int r = rnd(nb.size() + (WANDER ? 0 : 1));
                int nw = r < (int)nb.size() ? nb[r] : cells[idx];
                targets[idx] = nw;
                double ns = sc;
                if (nw != backup) {
                    nt = 0;
                    for (int i : triAt[backup]) touched[nt++] = i;
                    for (int i : triAt[nw]) { bool dup = false; for (int k = 0; k < nt; k++) if (touched[k] == i) dup = true; if (!dup) touched[nt++] = i; }
                    double before = 0, after = 0;
                    for (int k = 0; k < nt; k++) before += val(tris[touched[k]]);
                    cnt[backup]--; cnt[nw]++;
                    for (int k = 0; k < nt; k++) after += val(tris[touched[k]]);
                    ns = sc + (after - before);
                }
                if (WANDER && !(GOALS && GOAL_STRICT) ? ns >= sc : ns > sc) sc = ns;
                else { targets[idx] = backup; if (nw != backup) { cnt[nw]--; cnt[backup]++; } }
            }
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
    void init(istream &in) { bossInit(in); }
    string turn(istream &in, int t) { return bossTurn(in, t); }
};

// commands of the planner for player p of g, as engine tasks (invalid commands are dropped by Game::parse)
inline vector<Game::Task> growthTasks(Game &g, int p, Planner &pl, int turn, bool first) {
    if (first) { istringstream init(g.input(p, true, g.league >= 3)); pl.init(init); }
    istringstream in(g.input(p, false, g.league >= 3));
    string line = pl.turn(in, turn), err;
    vector<Game::Task> ts;
    g.parse(p, line, ts, err);
    return ts;
}
}  // namespace growth
// Top-style planner: imitates the economy of the top ladder players (player20 and co., see topgames/):
// - single units, every unit free to step each turn (no stacks, few idle units),
// - spawn from every usable triangle, then clear its corners the next turn so it resets, walk back, recapture, spawn
//   again (a 3-5 turn cycle per triangle),
// - kills by surrounding instead of attacks.
// One-turn coordinate descent in the engine over one variable per unit (stay or a neighbour) and per usable triangle
// (no spawn or a corner), opponent idle, with a cycle-aware evaluation. Used as a bot (bots/top.cpp) and as an
// opponent model of the bot9 search (C).
#include <random>

namespace topstyle {
struct Cfg {
    double wTri = 10, wUnit = 6, wHouse = 1.5, wCorner = 1.5, wBlocked = 4, wStack = 1.5, wRisk = 6, wOppTri = 10;
    int spawnEnd = 8;  // no spawns in the last spawnEnd turns
};

// p's view of g as player 0
inline Game asPlayer0(const Game &g, int p) {
    if (p == 0) return g;
    Game h = g;
    for (int v = 0; v < g.n; v++) {
        h.units[0][v] = g.units[1][v]; h.units[1][v] = g.units[0][v];
        h.rem[0][v] = g.rem[1][v]; h.rem[1][v] = g.rem[0][v];
    }
    swap(h.score[0], h.score[1]);
    for (auto &t : h.tri) {
        if (t.owner >= 0) t.owner = 1 - t.owner;
        if (t.initialOwner >= 0) t.initialOwner = 1 - t.initialOwner;
        swap(t.can[0], t.can[1]);
    }
    return h;
}

struct Planner {
    Cfg cfg;
    // returns player p's tasks for this turn (g: state at the start of the turn); evals: engine evaluations allowed
    // start: p's tasks to start the descent from (else stay / leave blocked corners); opp: predicted tasks of the
    // other player (else idle)
    vector<Game::Task> plan(const Game &g0, int p, int turn, long evals, mt19937 &rng,
                            const vector<Game::Task> *start = nullptr, const vector<Game::Task> *opp = nullptr) {
        Game g = asPlayer0(g0, p);
        vector<Game::Task> oppT;
        if (opp) for (auto t : *opp) { t.player = 1; oppT.push_back(t); }
        int n = g.n;
        vector<char> wasBlocked(g.tri.size());
        for (size_t i = 0; i < g.tri.size(); i++) wasBlocked[i] = g.tri[i].owner == -1 && !g.tri[i].can[0];
        // variables
        struct Var { int house, tri; vector<int> opts; int cur; };
        vector<Var> vars;
        for (int h = 0; h < n; h++)
            for (int u = 0; u < g.rem[0][h]; u++) {
                Var v{h, -1, {h}, 0};
                for (int w : g.nb[h]) v.opts.push_back(w);
                vars.push_back(v);
            }
        bool spawnOk = turn <= 200 - cfg.spawnEnd;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (!g.canUse(t, 0, 0)) continue;
            Var v{-1, (int)i, {-1, t.a, t.b, t.c}, 0};
            if (spawnOk) {  // start: the corner with the most free outside neighbours
                int bv = INT_MIN;
                for (int k = 1; k <= 3; k++) {
                    int c = v.opts[k], f = 0;
                    for (int w : g.nb[c]) if (!g.triHasNode(t, w)) f += g.units[1][w] ? -2 : g.units[0][w] ? 0 : 1;
                    if (f > bv) { bv = f; v.cur = k; }
                }
            }
            vars.push_back(v);
        }
        // start for units: leave corners of blocked triangles, otherwise stay
        for (auto &v : vars) {
            if (v.tri >= 0) continue;
            bool onBlocked = false;
            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.triHasNode(g.tri[i], v.house)) onBlocked = true;
            if (!onBlocked) continue;
            for (int o = 1; o < (int)v.opts.size(); o++) {
                int w = v.opts[o]; bool bad = g.units[1][w] > 0;
                for (size_t i = 0; i < g.tri.size() && !bad; i++) if (wasBlocked[i] && g.triHasNode(g.tri[i], w)) bad = true;
                if (!bad) { v.cur = o; break; }
            }
        }
        if (start) {  // moves: first step toward the target, one unit at a time; spawns: that corner
            for (auto &t : *start) {
                if (t.type == 1) {
                    int step = -1; auto d = g.bfs(t.b);
                    for (int nx : g.nb[t.a]) if (d[nx] < d[t.a]) { step = nx; break; }
                    if (step < 0) continue;
                    int left = t.d;
                    for (auto &v : vars) {
                        if (left <= 0) break;
                        if (v.tri >= 0 || v.house != t.a || v.cur != 0) continue;
                        for (int o = 1; o < (int)v.opts.size(); o++) if (v.opts[o] == step) { v.cur = o; left--; break; }
                    }
                } else if (t.type == 2) {
                    for (auto &v : vars) {
                        if (v.tri < 0) continue;
                        auto &u = g.tri[v.tri];
                        if (!(g.triHasNode(u, t.a) && g.triHasNode(u, t.b) && g.triHasNode(u, t.c))) continue;
                        for (int o = 1; o <= 3; o++) if (v.opts[o] == t.a) v.cur = o;
                    }
                }
            }
        }
        auto build = [&]() {
            vector<Game::Task> ts;
            map<pair<int, int>, int> mv;
            for (auto &v : vars) {
                int d = v.opts[v.cur];
                if (v.tri >= 0) {
                    if (d < 0) continue;
                    auto &t = g.tri[v.tri]; int o[3] = {t.a, t.b, t.c}; int k = d == t.a ? 0 : d == t.b ? 1 : 2;
                    Game::Task s; s.type = 2; s.player = 0; s.a = o[k]; s.b = o[(k + 1) % 3]; s.c = o[(k + 2) % 3];
                    ts.push_back(s);
                } else if (d != v.house) mv[{v.house, d}]++;
            }
            for (auto &m : mv) { Game::Task s; s.type = 1; s.player = 0; s.a = m.first.first; s.b = m.first.second; s.d = m.second; ts.push_back(s); }
            return ts;
        };
        long used = 0;
        auto score = [&]() {
            used++;
            Game h = g;
            auto ts = build();
            ts.insert(ts.end(), oppT.begin(), oppT.end());
            h.runTasks(ts);
            while (h.finalizeTurn()) {}
            return evaluate(h, wasBlocked, turn);
        };
        double best = score();
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool improved = true;
        while (improved && used < evals) {
            improved = false;
            shuffle(order.begin(), order.end(), rng);
            for (int i : order) {
                auto &v = vars[i];
                if (v.tri >= 0 && !spawnOk) continue;
                int keep = v.cur;
                for (int o = 0; o < (int)v.opts.size() && used < evals; o++) {
                    if (o == keep) continue;
                    v.cur = o;
                    double s = score();
                    if (s > best + 1e-9) { best = s; keep = o; improved = true; }
                }
                v.cur = keep;
                if (used >= evals) break;
            }
        }
        auto ts = build();
        for (auto &t : ts) t.player = p;
        return ts;
    }

    double evaluate(const Game &g, const vector<char> &wasBlocked, int turn) {
        double late = min(1.0, (201.0 - turn) / 30.0);  // units and cycles lose value near the end
        double v = cfg.wTri * g.ownedTris(0) - cfg.wOppTri * g.ownedTris(1);
        v += cfg.wUnit * late * (g.totalUnits(0) - g.totalUnits(1));
        int own[NODE_COUNT], houses = 0;
        for (int i = 0; i < g.n; i++) { own[i] = g.nodeOwner(i); houses += own[i] == 0 ? 1 : own[i] == 1 ? -1 : 0; }
        v += cfg.wHouse * houses;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (t.owner != 0 && t.can[0]) { int k = (own[t.a] == 0) + (own[t.b] == 0) + (own[t.c] == 0); v += cfg.wCorner * k * k; }
            if (wasBlocked[i] && t.owner == -1 && !t.can[0]) v -= cfg.wBlocked * late;
        }
        for (int h = 0; h < g.n; h++) {
            int u = g.units[0][h];
            if (!u) continue;
            if (u > 1) v -= cfg.wStack * (u - 1);
            // surroundable next turn: every neighbour enemy-advantaged, or empty of us and next to an enemy unit
            bool exposed = !g.nb[h].empty();
            for (int w : g.nb[h]) {
                if (g.units[1][w] > g.units[0][w]) continue;
                bool reach = false;
                if (g.units[0][w] == 0) for (int z : g.nb[w]) if (z != h && g.units[1][z] > 0) reach = true;
                if (!reach) { exposed = false; break; }
            }
            if (exposed) v -= cfg.wRisk * late * u;
        }
        return v;
    }
};

inline string commands(const vector<Game::Task> &ts) {
    string s;
    for (auto &t : ts) {
        if (!s.empty()) s += ';';
        if (t.type == 2) s += "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
        else if (t.type == 1) s += "MOVE " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
    }
    return s.empty() ? "WAIT" : s;
}
}  // namespace topstyle
#include <array>
#include <chrono>
#include <iostream>

#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
namespace bot9 {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
struct B9 {
    growth::Planner boss;
    int n = 0, turnNo = 0;
    mt19937 rng{7};
    double speedup = 0;  // > 0: overrides the SPEEDUP environment variable
    long evalLimit = 0;  // > 0: search budget in evaluations instead of time (deterministic)
    long lastEvals = 0;  // evaluations of the last turn's search
    // B: W_BLOCKED per triangle we used before this turn whose corners are still occupied (it cannot reset);
    // W_STACK per unit beyond the first on a house
    double W_BLOCKED = envd("W_BLOCKED", 0), W_STACK = envd("W_STACK", 0), wBlocked = 0;
    vector<char> wasBlocked;
    // C: opponent models the search scores each plan against (bit 1 growth loop, 2 idle, 4 top-style planner),
    // combined as (1 - OPP_WORST) * average + OPP_WORST * worst
    int OPP_MIX = envd("OPP_MIX", 1), OPP_TOP_EVALS = envd("OPP_TOP_EVALS", 300);
    double OPP_WORST = envd("OPP_WORST", 0);
    topstyle::Planner tp;
    // tunables (environment defaults; owners may overwrite them before the first turn)
    int SEARCH = envd("SEARCH", 1);
    int OPP_MODEL = envd("OPP_MODEL", 1);  // 1: opponent plays bot3 logic, 0: opponent stands still
    double BUDGET_MS = envd("BUDGET_MS", 35);
    // local machines are much faster than CodinGame (measured about 7x with the O3 pragma); the simulator sets SPEEDUP=7
    // so that local games get the search work of an online turn
    double SPEEDUP = envd("SPEEDUP", 1);
    // fast turn simulation; FASTCHECK compares it with the engine
    int FAST = envd("FAST", 1), FASTCHECK = envd("FASTCHECK", 0);
    // iterated local search after the first optimum: kick KICK random variables of the best plan, climb again, keep if better
    int ILS = envd("ILS", 1), KICK = envd("KICK", 2);
    #ifndef BOT5_KILLS_DEFAULT
    #define BOT5_KILLS_DEFAULT 0
    #endif
    // KILLS 1: try group moves that surround an enemy stack (every neighbour of it held by more of our units)
    int KILLS = envd("KILLS", BOT5_KILLS_DEFAULT);
    #ifndef BOT5_DEFENCE_DEFAULT
    #define BOT5_DEFENCE_DEFAULT 0
    #endif
    // DEFENCE 1: penalise stacks the opponent can surround next turn (W_THREAT per unit, replaces the W_RISK exposure term)
    // and try escape and reinforcement group moves for them
    int DEFENCE = envd("DEFENCE", BOT5_DEFENCE_DEFAULT);
    double W_THREAT = envd("W_THREAT", 8);
    #ifndef BOT5_EXPAND_DEFAULT
    #define BOT5_EXPAND_DEFAULT 0
    #endif
    // EXPAND 1: for the first EXPAND_TURNS turns, value held houses more (+EXPAND_HOUSE) and my capturable corners more
    // (x EXPAND_CORNER), so units spread out and claim ground early
    int EXPAND = envd("EXPAND", BOT5_EXPAND_DEFAULT), EXPAND_TURNS = envd("EXPAND_TURNS", 40);
    double EXPAND_HOUSE = envd("EXPAND_HOUSE", 4), EXPAND_CORNER = envd("EXPAND_CORNER", 2);
    #ifndef BOT5_ENDGAME_DEFAULT
    #define BOT5_ENDGAME_DEFAULT 0
    #endif
    // ENDGAME 1: over the last ENDGAME_TURNS turns, units (and threats to them) are worth less in proportion to the turns
    // left, since a late unit cannot earn back the triangle income spent on it
    int ENDGAME = envd("ENDGAME", BOT5_ENDGAME_DEFAULT), ENDGAME_TURNS = envd("ENDGAME_TURNS", 30);
    double MARGIN = envd("MARGIN", 2);  // minimum eval gain to deviate from the current plan
    double W_TRI = envd("W_TRI", 10), W_UNIT = envd("W_UNIT", 12), W_HOUSE = envd("W_HOUSE", 2),
                        W_CORNER = envd("W_CORNER", 1.5), W_OPP = envd("W_OPP", 1), W_RISK = envd("W_RISK", 8),
                        W_SCORE = envd("W_SCORE", 1);

    int PATHS = envd("PATHS", 1), PATH_OPTS = envd("PATH_OPTS", 12);  // path commands, max ADD_PATH options per triangle

    Game base;
    vector<pair<int, int>> linkable;  // possible new paths this turn (only listed in leagues with path commands)
    bool pathsOn = false;

    // my units the opponent could surround next turn: every neighbour of their house is opponent-held already, or could get
    // an opponent majority from opponent units one step away (each neighbour checked on its own)
    int threatenedUnits(const int *u0, const int *u1, const uint64_t *nbm, int n) {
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

    double wHouse, wCorner, wUnit, wThreat;  // this turn's weights (see EXPAND and ENDGAME)

    double evaluate(const Game &g) {
        double v = W_SCORE * (g.score[0] - g.score[1]);
        v += W_TRI * (g.ownedTris(0) - g.ownedTris(1));
        v += wUnit * (g.totalUnits(0) - g.totalUnits(1));
        int own[NODE_COUNT];
        int houses = 0;
        for (int i = 0; i < g.n; i++) {
            own[i] = g.nodeOwner(i);
            if (own[i] == 0) houses++; else if (own[i] == 1) houses--;
            if (g.units[0][i] > 1) v -= W_STACK * (g.units[0][i] - 1);
        }
        v += wHouse * houses;
        if (wBlocked > 0 && g.tri.size() == wasBlocked.size())
            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.tri[i].owner == -1 && !g.tri[i].can[0]) v -= wBlocked;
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

    vector<Game::Task> build(const vector<Var> &vars) {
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

    string toCommands(const vector<Game::Task> &tasks) {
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
    FastStatic FS;
    struct FastState {
        int units[2][NODE_COUNT], rem[2][NODE_COUNT];
        signed char owner[MAXT], init[MAXT];
        bool can[2][MAXT];
        int score[2];
        bool killed;
    };
    FastState FB;  // the current turn's state

    bool fastSetup() {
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
    inline bool fCanUse(const FastState &s, int t, int p, int u) {
        return s.owner[t] == p && s.init[t] == p && s.rem[p][FS.tc[t][0]] >= u && s.rem[p][FS.tc[t][1]] >= u && s.rem[p][FS.tc[t][2]] >= u;
    }
    inline bool fStrict(const FastState &s, const FTask &t) {
        if (t.type == 1) return t.a != t.b && s.rem[t.player][t.a] > 0;
        if (t.tri < 0) return false;
        if (t.type == 2) return fCanUse(s, t.tri, t.player, 0);
        return fCanUse(s, t.tri, t.player, 1) && (FS.tnb[t.tri] >> t.d & 1);
    }
    inline void fUse(FastState &s, int t, int u) {
        int p = s.owner[t];
        for (int k = 0; k < 3; k++) { int v = FS.tc[t][k]; int take = min(u, s.units[p][v]); s.units[p][v] -= take; s.rem[p][v] -= take; }
        s.can[p][t] = false; s.owner[t] = -1;
    }
    inline void fApply(FastState &s, const FTask &t) {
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
    vector<FTask> rKeep, rGroup, rRest, rApply, rLeft, rTasks, allBuf;
    void fRun(FastState &s, const vector<FTask> &tasks0) {
        s.killed = false;  // reset every turn, as in the referee
        vector<FTask> &keep = rKeep, &group = rGroup, &rest = rRest, &toApply = rApply, &leftover = rLeft, &tasks = rTasks;
        tasks.assign(tasks0.begin(), tasks0.end());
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
            tasks.swap(rest);
            tasks.insert(tasks.end(), leftover.begin(), leftover.end());
        }
    }
    // build(vars) as fast tasks, straight into out (same order as build + toFast); false: has path commands
    bool buildFast(const vector<Var> &vars, vector<FTask> &out) {
        out.clear();
        for (auto &v : vars) {
            if (v.kind == 0) continue;
            int o = v.opts[v.cur];
            if (o == -1) continue;
            if (o >= 20000) return false;
            auto &t = base.tri[v.tri];
            if (o < 1000) {
                int others[2], m = 0;
                for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;
                out.push_back(FTask{2, 0, o, others[0], others[1], 0, v.tri});
            } else out.push_back(FTask{0, 0, t.a, t.b, t.c, o - 1000, v.tri});
        }
        int cnt[NODE_COUNT], seen[NODE_COUNT], ns = 0;
        size_t i = 0;
        while (i < vars.size()) {
            if (vars[i].kind != 0) { i++; continue; }
            int h = vars[i].house; ns = 0;
            for (; i < vars.size() && vars[i].kind == 0 && vars[i].house == h; i++) {
                int o = vars[i].opts[vars[i].cur];
                if (o == h) continue;
                int k = 0; while (k < ns && seen[k] != o) k++;
                if (k == ns) { seen[ns] = o; cnt[ns++] = 0; }
                cnt[k]++;
            }
            for (int a = 1; a < ns; a++) for (int b = a; b > 0 && seen[b - 1] > seen[b]; b--) { swap(seen[b - 1], seen[b]); swap(cnt[b - 1], cnt[b]); }
            for (int k = 0; k < ns; k++) out.push_back(FTask{1, 0, h, seen[k], 0, cnt[k], -1});
        }
        return true;
    }
    inline uint64_t advMask(const FastState &s, int i) {
        uint64_t m = 0;
        for (int v = 0; v < FS.n; v++) if (s.units[i][v] > s.units[1 - i][v]) m |= 1ULL << v;
        return m;
    }
    inline int fOwner(const FastState &s, int v, uint64_t a0, uint64_t a1) {
        uint64_t nb = FS.nbm[v];
        if (nb) { if ((nb & ~a0) == 0) return 0; if ((nb & ~a1) == 0) return 1; }
        if (s.units[0][v] > s.units[1][v]) return 0;
        if (s.units[1][v] > s.units[0][v]) return 1;
        return -1;
    }
    bool fFinalize(FastState &s) {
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
    double fEvaluate(const FastState &s) {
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
            if (s.units[0][h] > 1) v -= W_STACK * (s.units[0][h] - 1);
            if (s.units[1][h] > 0) present1 |= 1ULL << h;
            if (s.units[0][h] == 0 && s.units[1][h] == 0) empty |= 1ULL << h;
        }
        v += wHouse * houses;
        if (wBlocked > 0 && FS.T == (int)wasBlocked.size())
            for (int t = 0; t < FS.T; t++) if (wasBlocked[t] && s.owner[t] == -1 && !s.can[0][t]) v -= wBlocked;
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
    int ROLLOUT = envd("ROLLOUT", 0), ROLL_SPAWN = envd("ROLL_SPAWN", 0), ROLL_OPP = envd("ROLL_OPP", 0);
    void cyclePolicy(const FastState &s, int p, vector<FTask> &out) {
        uint64_t blocked = 0, ownTriCorner = 0;
        for (int t = 0; t < FS.T; t++) {
            uint64_t m = (1ULL << FS.tc[t][0]) | (1ULL << FS.tc[t][1]) | (1ULL << FS.tc[t][2]);
            if (s.owner[t] == -1 && !s.can[p][t]) blocked |= m;
            if (s.owner[t] == p) ownTriCorner |= m;
        }
        blocked &= ~ownTriCorner;  // never give up a corner of a triangle we own
        int avail[NODE_COUNT];
        for (int v = 0; v < FS.n; v++) avail[v] = s.units[p][v];
        for (int v = 0; v < FS.n; v++) {  // clear blocked corners
            if (!avail[v] || !(blocked >> v & 1)) continue;
            for (uint64_t m = FS.nbm[v] & ~blocked; m; m &= m - 1) {
                int w = __builtin_ctzll(m);
                if (s.units[1 - p][w]) continue;
                out.push_back(FTask{1, p, v, w, 0, avail[v], -1}); avail[v] = 0; break;
            }
        }
        uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1), filled = 0;
        for (int t = 0; t < FS.T; t++) {  // step onto the empty corners of reset triangles
            if (s.owner[t] == p || !s.can[p][t]) continue;
            for (int k = 0; k < 3; k++) {
                int c = FS.tc[t][k];
                if ((filled >> c & 1) || s.units[0][c] || s.units[1][c] || fOwner(s, c, a0, a1) == p) continue;
                for (uint64_t m = FS.nbm[c]; m; m &= m - 1) {
                    int w = __builtin_ctzll(m);
                    if (avail[w] <= 0 || (blocked >> w & 1) || (avail[w] == 1 && (ownTriCorner >> w & 1))) continue;
                    out.push_back(FTask{1, p, w, c, 0, 1, -1}); avail[w]--; filled |= 1ULL << c; break;
                }
            }
        }
        if (ROLL_SPAWN) for (int t = 0; t < FS.T; t++)  // spawn everywhere
            if (fCanUse(s, t, p, 0)) out.push_back(FTask{2, p, FS.tc[t][0], FS.tc[t][1], FS.tc[t][2], 0, t});
    }
    vector<FTask> toFast(const vector<Game::Task> &tasks) {
        vector<FTask> r;
        r.reserve(tasks.size());
        for (auto &t : tasks) {
            FTask f{t.type, t.player, t.a, t.b, t.c, t.d, -1};
            if (t.type == 0 || t.type == 2) f.tri = FS.triOf(t.a, t.b, t.c);
            r.push_back(f);
        }
        return r;
    }

    bool readTurn(istream &cin, string &text, int n) {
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

    void parseState(const string &text) {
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

    void init(istream &cin) {
        string line;
        getline(cin, line);
        n = stoi(line);
        string init = line + "\n";
        base.n = n;
        for (int i = 0; i < n; i++) {
            getline(cin, line); init += line + "\n";
            istringstream ls(line); int id; ls >> id; ls >> base.X[id] >> base.Y[id];
        }
        { istringstream in(init); boss.init(in); }
        }
        string turnStep(istream &cin) {
            if (n == 0) init(cin);
            string text;
            if (!readTurn(cin, text, n)) return "";
            int turn = ++turnNo;
            {
            auto t0 = chrono::steady_clock::now();
            parseState(text);
            bool early = EXPAND && turn <= EXPAND_TURNS;
            wHouse = W_HOUSE + (early ? EXPAND_HOUSE : 0);
            wCorner = W_CORNER * (early ? EXPAND_CORNER : 1);
            double unitScale = ENDGAME ? min(1.0, (201.0 - turn) / ENDGAME_TURNS) : 1.0;
            wUnit = W_UNIT * unitScale;
            wThreat = W_THREAT * unitScale;
            wBlocked = W_BLOCKED * unitScale;
            wasBlocked.assign(base.tri.size(), 0);
            for (size_t i = 0; i < base.tri.size(); i++) wasBlocked[i] = base.tri[i].owner == -1 && !base.tri[i].can[0];
            string mine;
            { istringstream in(text); mine = boss.turn(in, turn); }
            double msMine = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
            if (!SEARCH) return mine;

            // predicted opponent move: the same logic from their side
            vector<Game::Task> oppTasks;
            if (OPP_MODEL) {
                istringstream in(base.input(1, false, false));
                string oppLine = boss.turn(in, turn), err;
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
            vector<vector<Game::Task>> oppM;
            if (OPP_MIX & 1) oppM.push_back(oppTasks);
            if (OPP_MIX & 2) oppM.push_back({});
            if (OPP_MIX & 4) oppM.push_back(tp.plan(base, 1, turn, OPP_TOP_EVALS, rng, &oppTasks, nullptr));
            if (oppM.empty()) oppM.push_back(oppTasks);
            vector<vector<FTask>> oppFM;
            for (auto &m : oppM) oppFM.push_back(fastOk ? toFast(m) : vector<FTask>());
            int curM = 0;
            auto slowScore = [&](const vector<Game::Task> &mineTasks) {
                Game g = base;
                vector<Game::Task> tasks = mineTasks;
                tasks.insert(tasks.end(), oppM[curM].begin(), oppM[curM].end());
                g.runTasks(tasks);
                while (g.finalizeTurn()) {}
                return evaluate(g);
            };
            auto score1 = [&]() {
                evals++;
                if (!fastOk || !buildFast(vars, allBuf)) return slowScore(build(vars));
                FastState st = FB;
                allBuf.insert(allBuf.end(), oppFM[curM].begin(), oppFM[curM].end());
                fRun(st, allBuf);
                while (fFinalize(st)) {}
                for (int r = 0; r < ROLLOUT && turn + r < 200; r++) {
                    evals++;
                    vector<FTask> pol;
                    cyclePolicy(st, 0, pol); if (ROLL_OPP) cyclePolicy(st, 1, pol);
                    fRun(st, pol);
                    while (fFinalize(st)) {}
                }
                double v = fEvaluate(st);
                if (FASTCHECK) {
                    double ref = slowScore(build(vars));
                    if (fabs(ref - v) > 1e-6) { static int bad = 0; if (bad++ < 20) cerr << "FASTCHECK mismatch turn " << turn << " fast " << v << " engine " << ref << endl; }
                }
                return v;
            };
            auto score = [&]() {
                if (oppM.size() == 1) { curM = 0; return score1(); }
                double sum = 0, worst = 1e18;
                for (curM = 0; curM < (int)oppM.size(); curM++) { double v = score1(); sum += v; worst = min(worst, v); }
                return (1 - OPP_WORST) * sum / oppM.size() + OPP_WORST * worst;
            };
            double best = score();
            double budget = (turn == 1 ? 500 : BUDGET_MS) / (speedup > 0 ? speedup : SPEEDUP);
            vector<int> order(vars.size());
            for (size_t i = 0; i < order.size(); i++) order[i] = i;
            bool timeUp = false;
            auto elapsed = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count(); };
            auto over = [&]() { lastEvals = evals; return evalLimit > 0 ? evals >= evalLimit : elapsed() > budget; };
            auto climb = [&](double &cur) {  // first-improvement passes over all variables until no change or time is up
                bool improved = true;
                while (improved && !timeUp) {
                    improved = false;
                    shuffle(order.begin(), order.end(), rng);
                    for (int i : order) {
                        if (over()) { timeUp = true; break; }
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
                    if (over()) { timeUp = true; break; }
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
                while (!timeUp && !over()) {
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
            return toCommands(build(vars));
            }
            return "";
        }

};
}  // namespace bot9

namespace v4r {
// Parameters: X(NAME, default). S_* are strategy modules (0 = off, 1 = on); the rest are numbers the arena tunes
// (0/1 integers are never mutated). Online each value can be overridden by an environment variable of the same name.
#define V4R_PARAMS                                                                                                   \
    X(S_BOT9, 1)       /* whole turn from our ladder bot's logic (bot9: growth loop + engine search); S_SEARCH refines it */ \
    X(B9_EPI, 9)       /* bot9 search evaluations per ITERS (arena/batch budgets); online it uses its own time budget */ \
    X(S_PUMP, 0)       /* after a spawn, every unit leaves the used triangle's corners next turn, so it can be recaptured */ \
    X(S_PUMP_SPAWN, 0) /* spawn from every usable owned triangle (more units, fewer points per turn) */          \
    X(S_PUMP_BACK, 0)  /* units next to a vacated triangle step back onto its corners to recapture it */         \
    X(S_PUMP_KEEP, 0)  /* S_PUMP: never clear a corner that also belongs to a triangle we own */               \
    X(B9_W_UNIT, -1)   /* bot9 eval weights (-1: bot9 default): unit (12) */                                     \
    X(B9_W_TRI, -1)    /* owned triangle (10) */                                                                \
    X(B9_W_HOUSE, -1)  /* held house (2) */                                                                     \
    X(B9_W_CORNER, -1) /* capturable corner (1.5) */                                                            \
    X(B9_W_THREAT, -1) /* unit the opponent can surround next turn (8) */                                       \
    X(B9_MARGIN, -1)   /* eval gain needed to leave the growth plan (2) */                                      \
    X(B9_EXPAND, -1)   /* early expansion weights on/off (0) */                                                 \
    X(B9_ENDGAME_TURNS, -1) /* units lose value over the last N turns (30) */                                  \
    X(B9_W_BLOCKED, -1) /* B: per used triangle still blocked by own units one turn later (0) */            \
    X(B9_W_STACK, -1)  /* B: per unit beyond the first on a house (0) */                                     \
    X(B9_OPP_MIX, -1)  /* C: opponent models, bits 1 growth, 2 idle, 4 top-style (1) */                       \
    X(B9_OPP_WORST, -1) /* C: weight of the worst opponent model vs the average (0) */                        \
    X(B9_OPP_TOP_EVALS, -1) /* C: evaluations of the top-style opponent prediction (300) */                   \
    X(B9_BUDGET_MS, 28) /* bot9 online search time per turn (bot9 default 35; limit 50, timeouts seen at 35) */ \
    X(B9_ROLLOUT, -1)  /* 5: lookahead turns after the searched turn, both sides on a spawn/clear/recapture policy (0) */ \
    X(B9_ROLL_SPAWN, -1) /* 5: rollout policy also spawns (0) */                                             \
    X(B9_ROLL_OPP, -1) /* 5: the opponent also follows the rollout policy (0: idle) */                        \
    X(PUMP_END, 10)    /* S_PUMP_SPAWN: no extra spawns in the last PUMP_END turns */                            \
    X(S_REFGROWTH, 1)  /* base plan of both players at the root = ladder bot growth loop (else v3 base plan) */ \
    X(S_SPAWN, 1)      /* spawn units from owned triangles */                                                   \
    X(S_ATTACK, 1)     /* attack big enemy stacks next to owned triangles */                                    \
    X(S_DEFEND, 1)     /* held corners keep enough units against adjacent enemy stacks */                       \
    X(S_HUNT, 1)       /* free units go to surround enemy stacks */                                             \
    X(S_EXPAND, 1)     /* leftover units walk toward houses we do not own */                                    \
    X(S_CYCLE, 1)      /* leave the corners of used triangles so they can be captured again */                  \
    X(S_SEARCH, 0)     /* improve our base plan by local search in the engine (v3 search; off: plain bot9) */                                \
    X(S_OPP, 1)        /* search predicts the opponent with the base plan (off: idle) */                        \
    X(S_THIN, 0)       /* no units on houses we own through all their neighbours */                             \
    X(S_SPREAD, 0)     /* leftover stacks split one unit per neighbour instead of moving whole */               \
    X(S_SPAWN_FRONT, 0) /* spawn on the corner nearest the next target (off: first corner) */                   \
    X(S_RUSH, 0)       /* early turns: prefer triangles toward the middle of the map */                         \
    X(S_HOLD, 0)       /* stop spawning above HOLD_UNITS units: keep triangles for points */                    \
    X(S_ENDGAME, 0)    /* last END_TURNS turns: no spawning, no vacating, only reachable triangles */           \
    X(S_DOMINATE, 0)   /* owning DOM_FRAC of the triangles: hold everything, go for the rest (80% wins) */      \
    X(S_CONTEST, 0)    /* prefer triangles the opponent is also about to capture */                             \
    X(S_STEAL, 0)      /* prefer enemy triangles (W_STEAL) over neutral ones */                                 \
    X(S_SNIPE, 0)      /* attack the last enemy-held corner of a triangle and move in the same turn */          \
    X(S_GUARD_ATTACK, 0) /* attack enemy stacks that threaten corners of our triangles */                       \
    X(S_SAFE, 0)       /* never step onto a house where we would have no own neighbour next to enemies */       \
    X(S_BLOCK, 0)      /* put a unit on a corner of triangles the opponent just used */                         \
    X(S_PATH_ADD, 0)   /* league 3: add a path that creates triangles we own */                                 \
    X(S_PATH_CUT, 0)   /* league 3: remove a path that destroys enemy triangles */                              \
    X(ROLLOUT, 2)      /* extra turns of base plans before evaluating */                                        \
    X(KICK, 2)         /* plan changes per search candidate */                                                  \
    X(ATK_MIN, 4)      /* attack a stack of at least this many units */                                         \
    X(SPAWN_CAP, 25)   /* never spawn above this many units */                                                 \
    X(SPAWN_STOP, 15)  /* no spawning in the last SPAWN_STOP turns */                                           \
    X(HOLD_UNITS, 14)  /* S_HOLD: spawn only below this many units */                                           \
    X(END_TURNS, 20)   /* S_ENDGAME: length of the endgame */                                                   \
    X(DOM_FRAC, 0.65)  /* S_DOMINATE: share of triangles owned that starts it */                                \
    X(RUSH_TURNS, 20)  /* S_RUSH: length of the opening */                                                      \
    X(W_RUSH, 1.0)     /* S_RUSH: extra value of a triangle at the centre */                                    \
    X(W_CONTEST, 0.5)  /* S_CONTEST: extra value per corner the opponent already owns */                        \
    X(W_BLOCK, 0.7)    /* S_BLOCK: target value of a blocking corner */                                         \
    X(PATH_GAIN, 2)    /* paths: minimum triangles gained (the used triangle is lost) */                       \
    X(HUNT_MIN, 2)     /* hunt stacks of at least this many units */                                            \
    X(HUNT_NEED, 4)    /* ... when surrounding needs at most this many units */                                 \
    X(ENDGAME, 30)     /* units lose value over the last ENDGAME turns */                                       \
    X(TRI_PLANS, 6)    /* triangles planned per turn */                                                         \
    X(W_COST_UNITS, 0.5) /* triangle choice: cost per unit needed (per turn of distance: 1) */                  \
    X(W_SCORE, 1.0)    /* score difference */                                                                   \
    X(W_TRI, 10.0)     /* owned triangle difference (capped by turns left) */                                   \
    X(W_UNIT, 8.0)     /* unit difference */                                                                    \
    X(W_HOUSE, 1.5)    /* owned house difference */                                                             \
    X(W_NEAR, 1.5)     /* capturable triangle with k corners owned: k*k */                                      \
    X(W_EXPOSE, 5.0)   /* per own unit one house away from being surrounded */                                  \
    X(W_EXPOSE_OPP, 3.0) /* same for enemy units, added */                                                      \
    X(W_STEAL, 2.0)    /* S_STEAL: target value of an enemy triangle vs a neutral one */                        \
    X(W_HUNT, 0.5)     /* target value per hunted enemy unit */                                                 \
    X(ITERS, 0)        /* search iterations per turn; 0: use the time budget (online). Arena and batch set it */ \
    X(BUDGET_MS, 40)   /* time per turn online */                                                               \
    X(FIRST_TURN_MS, 500)                                                                                       \
    X(SPEEDUP, 1)      /* local machines are ~7x faster than CodinGame; the arena sets it */                    \
    X(SEED, 12345)     /* search random seed */                                                                 \
    X(DEBUG, 0)        /* 1: debug lines on stderr (compiled out of shipped files, which define ONLINE) */

static const double WIN = 1e6;

// triangle actions: 0 none, 1..3 spawn on corner act-1, 4 attack house tgt, 5 add path corner pc -> tgt,
// 6 remove path corner pc -> tgt
struct Plan {
    vector<vector<int>> mv;    // mv[v][k]: units moved from v to its k-th neighbour
    vector<int> act, tgt, pc;  // per triangle
};

static Plan emptyPlan(const Game &g) {
    Plan P; P.mv.resize(g.n);
    for (int v = 0; v < g.n; v++) P.mv[v].assign(g.nb[v].size(), 0);
    P.act.assign(g.tri.size(), 0); P.tgt.assign(g.tri.size(), -1); P.pc.assign(g.tri.size(), 0);
    return P;
}
static int corner(const Tri &t, int k) { return k == 0 ? t.a : k == 1 ? t.b : t.c; }
static bool usable(const Game &g, const Tri &t, int p) { return t.owner == p && t.initialOwner == p; }
// enemy house next to the triangle with the most enemy units (-1 if none or the triangle cannot pay)
static int attackTarget(const Game &g, const Tri &t, int p) {
    if (!g.canUse(t, p, 1)) return -1;
    int o = 1 - p, best = -1;
    for (int v = 0; v < g.n; v++)
        if (g.units[o][v] > 0 && g.triHasNeighbor(t, v) && (best < 0 || g.units[o][v] > g.units[o][best])) best = v;
    return best;
}
static void addMove(const Game &g, Plan &P, int s, int w, int amt) {
    for (size_t k = 0; k < g.nb[s].size(); k++) if (g.nb[s][k] == w) { P.mv[s][k] += amt; return; }
}
static bool emptyTriangle(const Game &g, int a, int b, int c) {
    for (int x = 0; x < g.n; x++) if (g.inside(x, a, b, c)) return false;
    return true;
}

// ------------------------------------------------------------------------------------------------ engine glue
static void addTasks(const Game &g, int p, const Plan &P, vector<Game::Task> &out) {
    for (size_t i = 0; i < g.tri.size(); i++) {
        int a = P.act[i];
        if (!a) continue;
        auto &t = g.tri[i];
        Game::Task k; k.player = p;
        if (a == 4) { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = P.tgt[i]; }
        else {
            int s = a <= 3 ? a - 1 : P.pc[i];
            k.a = corner(t, s); k.b = corner(t, (s + 1) % 3); k.c = corner(t, (s + 2) % 3);
            if (a <= 3) k.type = 2;
            else { k.type = a == 5 ? 3 : 4; k.d = P.tgt[i]; if (k.type == 3) k.cost = g.dist2(k.a, k.d); }
        }
        out.push_back(k);
    }
    for (int v = 0; v < g.n; v++)
        for (size_t k = 0; k < g.nb[v].size(); k++)
            if (P.mv[v][k] > 0) { Game::Task m; m.type = 1; m.player = p; m.a = v; m.b = g.nb[v][k]; m.d = P.mv[v][k]; out.push_back(m); }
}
static void play(Game &h, const Plan &a, const Plan *b) {  // a: player 0, b: player 1 (null: idle)
    vector<Game::Task> ts;
    addTasks(h, 0, a, ts);
    if (b) addTasks(h, 1, *b, ts);
    h.runTasks(ts);
    while (h.finalizeTurn()) {}
}
static string commands(const Game &g, const Plan &P) {
    static const char *names[] = {"ATTACK", "MOVE", "SPAWN", "ADD_PATH", "REMOVE_PATH"};
    string s;
    vector<Game::Task> ts; addTasks(g, 0, P, ts);
    for (auto &t : ts) {
        if (!s.empty()) s += ';';
        s += names[t.type];
        if (t.type == 1) s += " " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
        else {
            s += " " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
            if (t.type != 2) s += " " + to_string(t.d);
        }
    }
    return s.empty() ? "WAIT" : s;
}

struct Bot : BotBase {
#define X(name, def) double name = def;
    V4R_PARAMS
#undef X
    int D[NODE_COUNT][NODE_COUNT];  // hop distances of the current graph
    mt19937 rng;
    Game g;
    int turnNo = 0;
    Budget budget;

    growth::Planner gp[2];  // ladder bot growth loop, one per player

    bot9::B9 b9;            // ladder bot turn logic

    // growth loop commands of player p as a Plan (moves become the engine's first step toward their target)
    Plan growthPlan(const Game &g0, int p, int turn) {
        Game g = g0;
        return fromTasks(g0, p, growth::growthTasks(g, p, gp[p], turn, turn == 1));
    }
    Plan fromTasks(const Game &g0, int p, const vector<Game::Task> &ts) {
        Plan P = emptyPlan(g0);
        vector<int> sent(g0.n, 0);
        for (auto &t : ts) {
            if (t.type == 1) {
                int amt = min(t.d, g0.rem[p][t.a] - sent[t.a]);
                if (amt <= 0) continue;
                auto d = g0.bfs(t.b);
                for (int nx : g0.nb[t.a]) if (d[nx] < d[t.a]) { addMove(g0, P, t.a, nx, amt); sent[t.a] += amt; break; }
                continue;
            }
            for (size_t i = 0; i < g0.tri.size(); i++) {
                auto &u = g0.tri[i];
                if (!(g0.triHasNode(u, t.a) && g0.triHasNode(u, t.b) && g0.triHasNode(u, t.c))) continue;
                int k = u.a == t.a ? 0 : u.b == t.a ? 1 : 2;
                if (t.type == 2) P.act[i] = 1 + k;
                else if (t.type == 0) { P.act[i] = 4; P.tgt[i] = t.d; }
                else { P.act[i] = t.type == 3 ? 5 : 6; P.pc[i] = k; P.tgt[i] = t.d; }
                break;
            }
        }
        return P;
    }

    Bot(const ParamGet &get) {
#define X(name, def) if (const char *v = get(#name)) name = atof(v);
        V4R_PARAMS
#undef X
        rng.seed((unsigned)SEED);
        if (B9_W_UNIT >= 0) b9.W_UNIT = B9_W_UNIT;
        if (B9_W_TRI >= 0) b9.W_TRI = B9_W_TRI;
        if (B9_W_HOUSE >= 0) b9.W_HOUSE = B9_W_HOUSE;
        if (B9_W_CORNER >= 0) b9.W_CORNER = B9_W_CORNER;
        if (B9_W_THREAT >= 0) b9.W_THREAT = B9_W_THREAT;
        if (B9_MARGIN >= 0) b9.MARGIN = B9_MARGIN;
        if (B9_EXPAND >= 0) b9.EXPAND = (int)B9_EXPAND;
        if (B9_ENDGAME_TURNS >= 0) b9.ENDGAME_TURNS = (int)B9_ENDGAME_TURNS;
        if (B9_ROLLOUT >= 0) b9.ROLLOUT = (int)B9_ROLLOUT;
        if (B9_ROLL_SPAWN >= 0) b9.ROLL_SPAWN = (int)B9_ROLL_SPAWN;
        if (B9_ROLL_OPP >= 0) b9.ROLL_OPP = (int)B9_ROLL_OPP;
        if (B9_BUDGET_MS >= 0) b9.BUDGET_MS = B9_BUDGET_MS;
        if (B9_W_BLOCKED >= 0) b9.W_BLOCKED = B9_W_BLOCKED;
        if (B9_W_STACK >= 0) b9.W_STACK = B9_W_STACK;
        if (B9_OPP_MIX >= 0) b9.OPP_MIX = (int)B9_OPP_MIX;
        if (B9_OPP_WORST >= 0) b9.OPP_WORST = B9_OPP_WORST;
        if (B9_OPP_TOP_EVALS >= 0) b9.OPP_TOP_EVALS = (int)B9_OPP_TOP_EVALS;
    }
#ifndef ONLINE
#define DLOG(...) do { if (DEBUG) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define DLOG(...) do {} while (0)
#endif

    // S_SAFE: after stepping from s to w, w has no own neighbour while enemies are next to it
    bool unsafe(const Game &g, int p, int s, int w) {
        int o = 1 - p, mine = 0, enemy = 0;
        for (int x : g.nb[w]) { if (g.units[p][x] > 0 && x != s) mine++; if (g.units[o][x] > 0) enemy++; }
        return enemy > 0 && mine == 0;
    }
    int nextStep(const Game &g, int p, int s, int c) {
        int o = 1 - p, best = -1, bs = INT_MIN;
        for (int w : g.nb[s]) {
            if (D[w][c] != D[s][c] - 1) continue;
            int sc = g.units[p][w] - 2 * g.units[o][w];
            if (S_SAFE && w != c && unsafe(g, p, s, w)) sc -= 1000;
            if (sc > bs) { bs = sc; best = w; }
        }
        if (S_SAFE && bs <= -1000 + 2 * NODE_COUNT && best != c && best >= 0 && unsafe(g, p, s, best)) return -1;
        return best;
    }

    // best path action of a usable triangle (league 3): gain in triangles, corner index, target house
    int pathAction(const Game &g, int p, const Tri &t, const vector<int> &own, int &bestK, int &bestD, int &type) {
        int o = 1 - p, best = 0;
        if (!g.canUse(t, p, 1)) return 0;
        for (int k = 0; k < 3; k++) {
            int a = corner(t, k);
            if (S_PATH_ADD)
                for (int d = 0; d < g.n; d++) {
                    if (d == a || g.adjacent(a, d) || g.dist(a, d) > MAX_PATH_LENGTH || own[a] != p || own[d] != p) continue;
                    int gain = 0;
                    for (int x : g.nb[a]) if (g.adjacent(x, d) && own[x] == p && emptyTriangle(g, a, d, x)) gain++;
                    if (gain > best && !g.blocked(a, d)) { best = gain; bestK = k; bestD = d; type = 5; }
                }
            if (S_PATH_CUT)
                for (int d : g.nb[a]) {
                    if (g.triHasNode(t, d)) continue;
                    int gain = 0;
                    for (auto &u : g.tri)
                        if (g.triHasNode(u, a) && g.triHasNode(u, d)) gain += u.owner == o ? 1 : u.owner == p ? -1 : 0;
                    if (gain > best) { best = gain; bestK = k; bestD = d; type = 6; }
                }
        }
        return best;
    }

    // ------------------------------------------------------------------------------------------------ base plan
    Plan basePlan(const Game &g, int p, int turn, bool root = false) {
        int o = 1 - p, n = g.n, left = 200 - turn, T = g.tri.size();
        Plan P = emptyPlan(g);
        vector<int> spare(n), own(n), need(n, 0), hneed(n, 0);
        vector<double> val(n, 0), hval(n, 0);
        vector<char> hold(n, 0);
        for (int v = 0; v < n; v++) { spare[v] = g.rem[p][v]; own[v] = g.nodeOwner(v); }
        int total = g.totalUnits(p);
        bool endgame = S_ENDGAME && left <= END_TURNS;
        bool dominate = S_DOMINATE && g.ownedTris(p) >= DOM_FRAC * T;
        auto triValue = [&](const Tri &t) {
            double w = 1;
            if (t.owner == o && S_STEAL) w *= W_STEAL;
            if (S_CONTEST && t.owner != o && t.can[o]) {
                int ko = (own[t.a] == o) + (own[t.b] == o) + (own[t.c] == o);
                w *= 1 + W_CONTEST * ko;
            }
            if (S_RUSH && turn <= RUSH_TURNS) { double cx = (g.X[t.a] + g.X[t.b] + g.X[t.c]) / 3.0; w *= 1 + W_RUSH * (1 - fabs(cx - 960) / 960); }
            if (dominate) w *= 3;
            return w;
        };
        // targets: missing corners of capturable triangles
        for (auto &t : g.tri) {
            if (!t.can[p] || t.owner == p) continue;
            int miss = 0;
            for (int k = 0; k < 3; k++) miss += own[corner(t, k)] != p;
            if (!miss) continue;
            double w = triValue(t) / miss;
            for (int k = 0; k < 3; k++) {
                int c = corner(t, k);
                if (own[c] == p) { if (miss == 1) hold[c] = 1; continue; }
                need[c] = max(need[c], max(1, g.units[o][c] + 1 - g.units[p][c]));
                val[c] += w;
                if (g.units[p][c] > 0) hold[c] = 1;
            }
        }
        // targets: houses around enemy stacks we can surround
        if (S_HUNT)
            for (int v = 0; v < n; v++) {
                if (g.units[o][v] < HUNT_MIN) continue;
                int miss = 0, tot = 0;
                for (int w : g.nb[v]) if (!(g.units[p][w] > g.units[o][w])) { miss++; tot += g.units[o][w] + 1 - g.units[p][w]; }
                if (!miss || tot > HUNT_NEED) continue;
                for (int w : g.nb[v])
                    if (!(g.units[p][w] > g.units[o][w])) { hneed[w] = max(hneed[w], g.units[o][w] + 1 - g.units[p][w]); hval[w] += W_HUNT * g.units[o][v] / miss; }
            }
        // targets: one corner of each triangle the opponent just used (they must own it again to recapture)
        if (S_BLOCK)
            for (auto &t : g.tri) {
                if (t.owner != -1 || t.can[o]) continue;
                int bc = -1, bd = NODE_COUNT;
                for (int k = 0; k < 3; k++) {
                    int c = corner(t, k);
                    if (g.units[p][c] > g.units[o][c]) { bc = -1; break; }  // already blocked
                    for (int s = 0; s < n; s++) if (g.rem[p][s] > 0 && D[s][c] < bd) { bd = D[s][c]; bc = c; }
                }
                if (bc >= 0) { hneed[bc] = max(hneed[bc], g.units[o][bc] + 1 - g.units[p][bc]); hval[bc] += W_BLOCK; }
            }
        // triangle actions
        vector<char> sniped(n, 0);
        int cap = S_HOLD ? min(SPAWN_CAP, HOLD_UNITS) : SPAWN_CAP;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (!usable(g, t, p)) continue;
            bool pay = g.canUse(t, p, 1);
            // snipe: kill the enemy units on the last corner we miss of a capturable triangle, step in this turn
            if (S_SNIPE && pay) {
                int bc = -1, bs = -1;
                for (auto &u : g.tri) {
                    if (!u.can[p] || u.owner == p) continue;
                    int miss = 0, mc = -1;
                    for (int k = 0; k < 3; k++) if (own[corner(u, k)] != p) { miss++; mc = corner(u, k); }
                    if (miss != 1 || g.units[o][mc] == 0 || sniped[mc] || !g.triHasNeighbor(t, mc)) continue;
                    for (int s : g.nb[mc])
                        if (spare[s] - (g.triHasNode(t, s) ? 1 : 0) >= 1 + (own[s] == p && hold[s] ? 1 : 0)) { bc = mc; bs = s; break; }
                    if (bc >= 0) break;
                }
                if (bc >= 0) {
                    P.act[i] = 4; P.tgt[i] = bc; sniped[bc] = 1;
                    for (int k = 0; k < 3; k++) spare[corner(t, k)]--;
                    addMove(g, P, bs, bc, 1); spare[bs]--;
                    continue;
                }
            }
            // guard: attack enemy stacks next to a corner of one of our triangles that they could take
            if (S_GUARD_ATTACK && pay) {
                int bh = -1;
                for (int h = 0; h < n; h++) {
                    if (g.units[o][h] == 0 || !g.triHasNeighbor(t, h)) continue;
                    bool threat = false;
                    for (auto &u : g.tri)
                        if (u.owner == p) for (int k = 0; k < 3; k++) { int c = corner(u, k); if (g.adjacent(c, h) && g.units[o][h] >= g.units[p][c]) threat = true; }
                    if (threat && (bh < 0 || g.units[o][h] > g.units[o][bh])) bh = h;
                }
                if (bh >= 0) { P.act[i] = 4; P.tgt[i] = bh; for (int k = 0; k < 3; k++) spare[corner(t, k)]--; continue; }
            }
            if (S_ATTACK) {
                int h = attackTarget(g, t, p);
                if (h >= 0 && g.units[o][h] >= ATK_MIN) {
                    P.act[i] = 4; P.tgt[i] = h;
                    for (int k = 0; k < 3; k++) spare[corner(t, k)]--;
                    continue;
                }
            }
            if (root && g.league >= 3 && (S_PATH_ADD || S_PATH_CUT) && pay) {
                int k = 0, d = -1, type = 0;
                if (pathAction(g, p, t, own, k, d, type) >= PATH_GAIN) {
                    P.act[i] = type; P.pc[i] = k; P.tgt[i] = d;
                    for (int kk = 0; kk < 3; kk++) spare[corner(t, kk)]--;
                    continue;
                }
            }
            if (S_SPAWN && !endgame && !dominate && total < cap && left > SPAWN_STOP) {
                int bk = 0;
                if (S_SPAWN_FRONT) {
                    int bd = INT_MAX;
                    for (int k = 0; k < 3; k++)
                        for (int x = 0; x < n; x++) if (need[x] > 0 && D[corner(t, k)][x] < bd) { bd = D[corner(t, k)][x]; bk = k; }
                }
                P.act[i] = 1 + bk; total++;
                continue;
            }
            for (int k = 0; k < 3; k++) hold[corner(t, k)] = 1;  // kept triangle: hold its corners
        }
        for (int v = 0; v < n; v++) spare[v] = max(0, spare[v]);
        // corners of triangles we used (or use now) must be emptied before the triangle can be captured again
        vector<char> vac(n, 0);
        if (S_CYCLE && !endgame && !dominate) {
            vector<char> kept(n, 0);
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                bool used = (!t.can[p] && t.owner != p) || (P.act[i] >= 1 && P.act[i] <= 3);
                for (int k = 0; k < 3; k++) { if (used) vac[corner(t, k)] = 1; if (t.owner == p && P.act[i] == 0) kept[corner(t, k)] = 1; }
            }
            for (int v = 0; v < n; v++) if (kept[v]) vac[v] = 0; else if (vac[v]) { hold[v] = 0; need[v] = 0; }
        }
        vector<int> need0 = need;
        // units that stay to hold houses
        for (int v = 0; v < n; v++) {
            if (spare[v] <= 0 || !hold[v]) continue;
            int keep = 1;
            if (S_DEFEND) {
                int mx = 0;
                for (int w : g.nb[v]) mx = max(mx, g.units[o][w]);
                keep = max(keep, g.units[o][v] + mx + 1);
            }
            if (S_THIN && g.units[o][v] == 0 && !g.nb[v].empty()) {  // owned through its neighbours: no units needed
                bool all = true;
                for (int w : g.nb[v]) if (!(g.units[p][w] > g.units[o][w] && hold[w])) { all = false; break; }
                if (all) keep = 0;
            }
            if (need[v] > 0) keep = spare[v];
            spare[v] -= min(spare[v], keep);
        }
        if (p == 0) {
            int nt = 0, ns = 0, nv = 0, nh = 0;
            for (int v = 0; v < n; v++) { nt += need[v] > 0; ns += spare[v]; nv += vac[v]; nh += hold[v]; }
            DLOG("base t%d: targets %d spare %d vacate %d hold %d units %d\n", turn, nt, ns, nv, nh, g.totalUnits(0));
        }
        // triangle by triangle: the one cheapest to complete gets units on all its missing corners
        vector<int> arrive(n, 0);
        for (int v = 0; v < n; v++) if (sniped[v]) arrive[v] = 1 + g.units[p][v];
        vector<char> doneT(g.tri.size(), 0);
        auto missNeed = [&](int c) { return own[c] == p ? 0 : max(1, g.units[o][c] + 1 - g.units[p][c]) - arrive[c]; };
        auto nearestSrc = [&](int c) { int bs = -1; for (int s = 0; s < n; s++) if (spare[s] > 0 && s != c && D[s][c] < NODE_COUNT && (bs < 0 || D[s][c] < D[bs][c])) bs = s; return bs; };
        for (int iter = 0; iter < TRI_PLANS; iter++) {
            int bt = -1; double bsc = 0;
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                if (doneT[i] || !t.can[p] || t.owner == p) continue;
                int maxD = 0, units = 0; bool ok = true;
                for (int k = 0; k < 3 && ok; k++) {
                    int c = corner(t, k), nd = missNeed(c);
                    if (nd <= 0) continue;
                    int s = nearestSrc(c);
                    if (s < 0) { ok = false; break; }
                    maxD = max(maxD, D[s][c]); units += nd;
                }
                if (!ok || (endgame && maxD >= left)) continue;
                double sc = triValue(t) / (1 + maxD + W_COST_UNITS * units);
                if (sc > bsc) { bsc = sc; bt = i; }
            }
            if (bt < 0) break;
            doneT[bt] = 1;
            for (int k = 0; k < 3; k++) {
                int c = corner(g.tri[bt], k), nd = missNeed(c);
                while (nd > 0) {
                    int s = nearestSrc(c);
                    if (s < 0) break;
                    int amt = min(spare[s], nd), w = nextStep(g, p, s, c);
                    if (w < 0) break;
                    addMove(g, P, s, w, amt); spare[s] -= amt; nd -= amt; arrive[c] += amt;
                }
            }
        }
        // hunting and blocking: free units to single houses, best value per distance first
        while (true) {
            double best = 0; int bs = -1, bc = -1;
            for (int s = 0; s < n; s++) {
                if (spare[s] <= 0) continue;
                for (int c = 0; c < n; c++) {
                    if (hneed[c] <= 0 || c == s || D[s][c] >= NODE_COUNT) continue;
                    double sc = hval[c] / (1 + D[s][c]);
                    if (sc > best) { best = sc; bs = s; bc = c; }
                }
            }
            if (bs < 0) break;
            int amt = min(spare[bs], hneed[bc]), w = nextStep(g, p, bs, bc);
            if (w < 0) { hneed[bc] = 0; continue; }
            addMove(g, P, bs, w, amt); spare[bs] -= amt; hneed[bc] -= amt;
        }
        // leftover units on corners to empty step to a neighbour outside them, toward the targets
        for (int s = 0; s < n; s++) {
            if (!vac[s] || spare[s] <= 0) continue;
            int bw = -1; double bsc = -1e9;
            for (int w : g.nb[s]) {
                if (vac[w] || (S_SAFE && unsafe(g, p, s, w))) continue;
                int dm = NODE_COUNT;
                for (int x = 0; x < n; x++) if (need0[x] > 0) dm = min(dm, D[w][x]);
                double sc = -dm + 0.5 * (g.units[p][w] - 2 * g.units[o][w]);
                if (sc > bsc) { bsc = sc; bw = w; }
            }
            if (bw >= 0) { addMove(g, P, s, bw, spare[s]); spare[s] = 0; }
        }
        // leftover units walk toward houses we do not own (S_SPREAD: one unit per neighbour)
        if (S_EXPAND)
            for (int s = 0; s < n; s++) {
                if (spare[s] <= 0) continue;
                if (S_SPREAD && spare[s] > 1) {
                    for (int w : g.nb[s]) {
                        if (spare[s] <= 1) break;
                        if (own[w] == p || g.units[o][w] > 0 || (S_SAFE && unsafe(g, p, s, w))) continue;
                        addMove(g, P, s, w, 1); spare[s]--;
                    }
                }
                int bx = -1;
                for (int x = 0; x < n; x++) if (own[x] != p && x != s && (bx < 0 || D[s][x] < D[s][bx])) bx = x;
                if (bx < 0 || D[s][bx] >= NODE_COUNT) continue;
                int w = nextStep(g, p, s, bx);
                if (w >= 0) { addMove(g, P, s, w, spare[s]); spare[s] = 0; }
            }
        return P;
    }

    // ------------------------------------------------------------------------------------------------ evaluation
    double evaluate(const Game &g, int p, int turn) {  // state after `turn` was played
        int o = 1 - p, left = max(0, 200 - turn), T = g.tri.size();
        int tp = g.ownedTris(p), to = g.ownedTris(o), up = g.totalUnits(p), uo = g.totalUnits(o);
        double ds = g.score[p] - g.score[o];
        if (tp >= T * 0.8) return WIN + ds;
        if (to >= T * 0.8) return -WIN + ds;
        if (up == 0 && tp == 0) return -WIN + ds;
        if (uo == 0 && to == 0) return WIN + ds;
        if (left == 0) return (ds > 0 ? WIN : ds < 0 ? -WIN : 0) + ds;
        double v = W_SCORE * ds + min(W_TRI, (double)left) * (tp - to) + W_UNIT * min(1.0, left / (double)ENDGAME) * (up - uo);
        int own[NODE_COUNT];
        for (int x = 0; x < g.n; x++) { own[x] = g.nodeOwner(x); v += W_HOUSE * (own[x] == p ? 1 : own[x] == o ? -1 : 0); }
        for (auto &t : g.tri) {
            if (t.owner == -1 || t.owner == o) if (t.can[p]) { int k = (own[t.a] == p) + (own[t.b] == p) + (own[t.c] == p); if (k < 3) v += W_NEAR * k * k; }
            if (t.owner == -1 || t.owner == p) if (t.can[o]) { int k = (own[t.a] == o) + (own[t.b] == o) + (own[t.c] == o); if (k < 3) v -= W_NEAR * k * k; }
        }
        for (int x = 0; x < g.n; x++)
            for (int q = 0; q < 2; q++) {
                if (!g.units[q][x]) continue;
                int free = 0;
                for (int w : g.nb[x]) free += !(g.units[1 - q][w] > g.units[q][w]);
                if (free <= 1) v += (q == p ? -W_EXPOSE : W_EXPOSE_OPP) * g.units[q][x];
            }
        return v;
    }

    // ------------------------------------------------------------------------------------------------ search
    double scorePlan(const Game &g, const Plan &mine, const Plan *opp, int turn) {
        Game h = g;
        play(h, mine, opp);
        int t = turn;
        for (int r = 0; r < ROLLOUT && t < 200; r++) {
            t++;
            Plan a = basePlan(h, 0, t), b = S_OPP ? basePlan(h, 1, t) : Plan();
            play(h, a, S_OPP ? &b : nullptr);
        }
        return evaluate(h, 0, t);
    }
    void mutate(const Game &g, Plan &P) {
        vector<int> movable, tris;
        for (int v = 0; v < g.n; v++) if (g.rem[0][v] > 0 && !g.nb[v].empty()) movable.push_back(v);
        for (size_t i = 0; i < g.tri.size(); i++) if (usable(g, g.tri[i], 0)) tris.push_back(i);
        if (movable.empty() && tris.empty()) return;
        if (movable.empty() || (!tris.empty() && rng() % 4 == 0)) {
            int i = tris[rng() % tris.size()];
            int h = attackTarget(g, g.tri[i], 0), a = rng() % (h >= 0 ? 5 : 4);
            P.act[i] = a; P.tgt[i] = a == 4 ? h : -1;
            return;
        }
        int v = movable[rng() % movable.size()], deg = g.nb[v].size();
        int stay = g.rem[0][v];
        for (int k = 0; k < deg; k++) stay -= P.mv[v][k];
        stay = max(0, stay);
        auto cnt = [&](int opt) { return opt == 0 ? stay : P.mv[v][opt - 1]; };
        vector<int> from;
        for (int opt = 0; opt <= deg; opt++) if (cnt(opt) > 0) from.push_back(opt);
        if (from.empty()) return;
        int i = from[rng() % from.size()], j = rng() % (deg + 1);
        if (j == i) j = (j + 1) % (deg + 1);
        int amt = rng() % 2 ? cnt(i) : 1 + rng() % cnt(i);
        if (i > 0) P.mv[v][i - 1] -= amt;
        if (j > 0) P.mv[v][j - 1] += amt;
    }

    // S_PUMP*: rewrites the bot9 command line (top-player economy: spawn, clear the corners, recapture, spawn again)
    string pump(const string &line, int turn) {
        Game h = g; vector<Game::Task> ts; string err; h.parse(0, line, ts, err);
        vector<array<int, 3>> mv;  // from, first step, amount
        vector<Game::Task> other;
        for (auto &t : ts) {
            if (t.type != 1) { other.push_back(t); continue; }
            int amt = min(t.d, g.rem[0][t.a]);
            for (int nx : g.nb[t.a]) if (D[t.b][nx] < D[t.b][t.a]) { mv.push_back({t.a, nx, amt}); break; }
        }
        vector<char> used(g.tri.size(), 0);
        for (auto &t : other) if (Tri *tr = g.findTri(t.a, t.b, t.c)) used[tr - &g.tri[0]] = 1;
        if (S_PUMP_SPAWN && turn <= 200 - PUMP_END)
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                if (used[i] || !g.canUse(t, 0, 0)) continue;
                int best = t.a, bv = INT_MIN;  // spawn on the corner with the most free neighbours (frontier)
                for (int v : {t.a, t.b, t.c}) {
                    int f = 0; for (int w : g.nb[v]) if (!g.triHasNode(t, w)) f += g.units[1][w] ? -2 : 1;
                    if (f > bv) { bv = f; best = v; }
                }
                int o[3] = {t.a, t.b, t.c}; int k = best == t.a ? 0 : best == t.b ? 1 : 2;
                Game::Task s; s.type = 2; s.player = 0; s.a = best; s.b = o[(k + 1) % 3]; s.c = o[(k + 2) % 3];
                other.push_back(s); used[i] = 1;
            }
        // corners that must be empty at the end of this turn: used (not yet reset) triangles
        vector<char> clear(g.n, 0), isCorner(g.n, 0);
        for (auto &t : g.tri) {
            for (int v : {t.a, t.b, t.c}) isCorner[v] = 1;
            if (S_PUMP && t.owner == -1 && !t.can[0]) for (int v : {t.a, t.b, t.c}) clear[v] = 1;
        }
        if (S_PUMP_KEEP) for (auto &t : g.tri) if (t.owner == 0) for (int v : {t.a, t.b, t.c}) clear[v] = 0;
        auto threat = [&](int x) {  // enemy-advantaged neighbours (surround risk)
            int k = 0; for (int w : g.nb[x]) k += g.units[1][w] > 0; return k;
        };
        if (S_PUMP) {
            for (auto &m : mv) if (clear[m[1]] && !clear[m[0]]) m[1] = m[0];  // do not walk onto a corner to clear
            vector<int> moving(g.n, 0);
            for (auto &m : mv) if (m[1] != m[0]) moving[m[0]] += m[2];
            for (auto &m : mv) if (clear[m[0]] && clear[m[1]]) { moving[m[0]] -= m[2]; m[2] = 0; }
            for (int v = 0; v < g.n; v++) {
                if (!clear[v]) continue;
                int left = g.rem[0][v] - moving[v];
                if (left <= 0) continue;
                int bx = -1; double bs = -1e9;
                for (int x : g.nb[v]) {
                    if (clear[x] || (int)g.nb[x].size() == 0) continue;
                    if (g.units[1][x] > 0) continue;
                    if ((int)g.nb[x].size() <= threat(x)) continue;  // would be surrounded
                    double sc = -2.0 * threat(x) - g.units[0][x] - (isCorner[x] ? 0.5 : 0);
                    for (int w : g.nb[x]) if (clear[w]) sc += 0.3;  // close to the triangle for the way back
                    if (sc > bs) { bs = sc; bx = x; }
                }
                if (bx >= 0) mv.push_back({v, bx, left});
            }
        }
        if (S_PUMP_BACK) {
            // a vacated triangle (reset, empty corners, not owned): send one adjacent unit onto every corner we do not own
            vector<int> spare(g.n, 0);
            for (int v = 0; v < g.n; v++) spare[v] = g.rem[0][v];
            for (auto &m : mv) if (m[1] != m[0]) spare[m[0]] -= m[2];
            vector<char> taken(g.n, 0);
            for (auto &t : g.tri) {
                if (t.owner != -1 || !t.can[0] || g.units[0][t.a] + g.units[0][t.b] + g.units[0][t.c] > 0) continue;
                if (g.units[1][t.a] + g.units[1][t.b] + g.units[1][t.c] > 0) continue;
                vector<array<int, 2>> plan; bool ok = true;
                for (int c : {t.a, t.b, t.c}) {
                    int src = -1;
                    for (int w : g.nb[c]) if (!g.triHasNode(t, w) && spare[w] > (taken[w] ? taken[w] : 0) && !clear[w]) { src = w; break; }
                    if (src < 0) { ok = false; break; }
                    taken[src]++; plan.push_back({src, c});
                }
                if (!ok) { for (auto &q : plan) taken[q[0]]--; continue; }
                for (auto &q : plan) mv.push_back({q[0], q[1], 1});
            }
            // keep the totals per source within the units there
            vector<int> out(g.n, 0);
            for (auto &m : mv) if (m[1] != m[0]) { int a = min(m[2], g.rem[0][m[0]] - out[m[0]]); m[2] = max(0, a); out[m[0]] += m[2]; }
        }
        string s;
        for (auto &t : other) {
            if (!s.empty()) s += ';';
            if (t.type == 2) s += "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
            else if (t.type == 0) s += "ATTACK " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c) + " " + to_string(t.d);
            else s += string(t.type == 3 ? "ADD_PATH " : "REMOVE_PATH ") + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c) + " " + to_string(t.d);
        }
        for (auto &m : mv) if (m[1] != m[0] && m[2] > 0) { if (!s.empty()) s += ';'; s += "MOVE " + to_string(m[0]) + " " + to_string(m[1]) + " " + to_string(m[2]); }
        return s.empty() ? "WAIT" : s;
    }

    string turn(istream &in) override {
        if (!readTurn(in, g, turnNo == 0)) return "";
        int turn = ++turnNo;
        budget.start((turn == 1 ? FIRST_TURN_MS : BUDGET_MS) / SPEEDUP, (long)ITERS);
        if (!S_BOT9 || S_SEARCH || S_PUMP || S_PUMP_SPAWN || S_PUMP_BACK)  // hop table: not needed by plain bot9 turns
            for (int s = 0; s < g.n; s++) { auto d = g.bfs(s); for (int x = 0; x < g.n; x++) D[s][x] = d[x]; }
        if (S_BOT9) {
            istringstream text(g.input(0, turn == 1, g.league >= 3));
            b9.speedup = SPEEDUP; b9.evalLimit = ITERS > 0 ? (long)(ITERS * B9_EPI) : 0;
            string line = b9.turnStep(text);
            DLOG("bot9 t%d evals %ld\n", turn, b9.lastEvals);
            if (S_PUMP || S_PUMP_SPAWN || S_PUMP_BACK) line = pump(line, turn);
            if (!S_SEARCH) return line.empty() ? "WAIT" : line;
            Game h = g; vector<Game::Task> ts; string err; h.parse(0, line, ts, err);
            Plan best = fromTasks(g, 0, ts), opp = S_OPP ? basePlan(g, 1, turn) : Plan();
            const Plan *op = S_OPP ? &opp : nullptr;
            double bestV = scorePlan(g, best, op, turn);
            Plan cur = best; double curV = bestV;
            while (budget.more()) {
                Plan cand = cur;
                int kicks = 1 + rng() % max(1, (int)KICK);
                for (int k = 0; k < kicks; k++) mutate(g, cand);
                double v = scorePlan(g, cand, op, turn);
                if (v >= curV) { cur = cand; curV = v; if (v > bestV) { best = cand; bestV = v; } }
            }
            return commands(g, best);
        }
        Plan best = S_REFGROWTH ? growthPlan(g, 0, turn) : basePlan(g, 0, turn, true);
        Plan opp = S_REFGROWTH ? growthPlan(g, 1, turn) : Plan();  // keeps the opponent's planner in step every turn
        if (S_SEARCH) {
            if (S_OPP && !S_REFGROWTH) opp = basePlan(g, 1, turn);
            const Plan *op = S_OPP ? &opp : nullptr;
            double bestV = scorePlan(g, best, op, turn);
            Plan cur = best; double curV = bestV;
            while (budget.more()) {
                Plan cand = cur;
                int kicks = 1 + rng() % max(1, (int)KICK);
                for (int k = 0; k < kicks; k++) mutate(g, cand);
                double v = scorePlan(g, cand, op, turn);
                if (v >= curV) { cur = cand; curV = v; if (v > bestV) { best = cand; bestV = v; } }
            }
        }
        return commands(g, best);
    }
};
}  // namespace v4r
#undef DLOG

#define X(name, def) #name "=" #def " "
BOT_MAIN("v4r", v4r::Bot, V4R_PARAMS)
#undef X
