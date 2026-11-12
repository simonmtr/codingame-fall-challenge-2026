// Frontier v2: build coordinated capture campaigns, then improve the full turn
// against several plausible opponent responses in the exact referee simulator.
#include "api.h"
#include "growth.h"
#include "topstyle.h"

#define X(name, def) #name "=" #def " "
#define F2_PARAMS \
    X(ITERS, 0) \
    X(EPI, 8) \
    X(BUDGET_MS, 26) \
    X(FIRST_TURN_MS, 300) \
    X(SPEEDUP, 1) \
    X(SEED, 2026) \
    X(S_THREAT, 1) \
    X(S_DEFENCE, 1) \
    X(S_GROWTH_SEED, 1) \
    X(S_FLOW_THREAT, 1) \
    X(S_MULTI_FRONT, 1) \
    X(S_PATHS, 1) \
    X(S_PATH_REPLY, 1) \
    X(PATH_OPTS, 3) \
    X(PREDICT_EVALS, 80) \
    X(SPAWN_CAP, 36) \
    X(SPAWN_END, 10) \
    X(W_SCORE, 1.0) \
    X(W_TRI, 12.0) \
    X(W_UNIT, 16.0) \
    X(W_HOUSE, 1.5) \
    X(W_CORNER, 1.6) \
    X(W_ROUTE, 1.2) \
    X(W_BLOCKED, 6.0) \
    X(W_STACK, 1.0) \
    X(W_RISK, 8.0) \
    X(W_ATTACK_THREAT, 4.0) \
    X(W_PATH, 1.0) \
    X(W_OPP_WORST, 0.35)

namespace frontier_planner_v2 {
struct Bot : BotBase {
    int ITERS=0, EPI=8, BUDGET_MS=26, FIRST_TURN_MS=300, SPEEDUP=1;
    int SEED=2026, S_THREAT=1, S_DEFENCE=1, S_GROWTH_SEED=1;
    int S_FLOW_THREAT=1, S_MULTI_FRONT=1, S_PATHS=1, S_PATH_REPLY=1, PATH_OPTS=3;
    int PREDICT_EVALS=80, SPAWN_CAP=36, SPAWN_END=10;
    double W_SCORE=1.0, W_TRI=12.0, W_UNIT=16.0, W_HOUSE=1.5;
    double W_CORNER=1.6, W_ROUTE=1.2, W_BLOCKED=6.0, W_STACK=1.0;
    double W_RISK=8.0, W_ATTACK_THREAT=4.0, W_PATH=1.0, W_OPP_WORST=0.35;
    Game g;
    vector<vector<int>> hops;
    bool first=true;
    int turnNo=0;
    growth::Planner growthModel;
    growth::Planner growthSeedModel;
    topstyle::Planner topModel;
    mt19937 rng{2026};

    struct Var {
        int kind;                 // 0: one unit, 1: one owned triangle's action
        int source=-1, tri=-1;
        vector<int> opts;         // unit destination; triangle: none/spawn/attack/add-path/remove-path
        int cur=0;
    };
    vector<Var> vars;
    vector<vector<int>> unitAt;
    vector<vector<int>> legalPathEnds;
    double addPathScores[2][NODE_COUNT][NODE_COUNT]{};
    vector<int> triVar;
    set<array<int,3>> blockedAtStart;

    static array<int,3> triKey(const Tri &t) {
        array<int,3> k={t.a,t.b,t.c}; sort(k.begin(),k.end()); return k;
    }
    static int addPathOpt(int a,int b) { return 20000+100*a+b; }
    static int removePathOpt(int a,int b) { return 30000+100*a+b; }

    explicit Bot(const ParamGet &get) {
#define READ(name) if (const char *p=get(#name)) name=atof(p)
        READ(ITERS); READ(EPI); READ(BUDGET_MS); READ(FIRST_TURN_MS); READ(SPEEDUP);
        READ(SEED); READ(S_THREAT); READ(S_DEFENCE); READ(S_GROWTH_SEED);
        READ(S_FLOW_THREAT); READ(S_MULTI_FRONT); READ(S_PATHS); READ(S_PATH_REPLY); READ(PATH_OPTS);
        READ(PREDICT_EVALS); READ(SPAWN_CAP); READ(SPAWN_END);
        READ(W_SCORE); READ(W_TRI); READ(W_UNIT); READ(W_HOUSE); READ(W_CORNER);
        READ(W_ROUTE); READ(W_BLOCKED); READ(W_STACK); READ(W_RISK);
        READ(W_ATTACK_THREAT); READ(W_PATH); READ(W_OPP_WORST);
#undef READ
        rng.seed((unsigned)SEED);
        topModel.cfg.wTri=10.0; topModel.cfg.wOppTri=10.0;
        topModel.cfg.wUnit=7.0; topModel.cfg.wHouse=1.5;
        topModel.cfg.wCorner=1.5; topModel.cfg.wBlocked=5.0;
        topModel.cfg.wStack=1.0; topModel.cfg.wRisk=7.0;
        topModel.cfg.spawnEnd=SPAWN_END;
    }

    static Game::Task moveTask(int p,int a,int b,int amount) {
        Game::Task t{}; t.type=1; t.player=p; t.a=a; t.b=b; t.d=amount; return t;
    }
    static Game::Task spawnTask(const Tri &tr,int p,int c) {
        int q[3]={tr.a,tr.b,tr.c}, k=c==tr.a?0:c==tr.b?1:2;
        Game::Task t{}; t.type=2; t.player=p;
        t.a=q[k]; t.b=q[(k+1)%3]; t.c=q[(k+2)%3]; return t;
    }
    static Game::Task attackTask(const Tri &tr,int p,int h) {
        Game::Task t{}; t.type=0; t.player=p; t.a=tr.a; t.b=tr.b; t.c=tr.c; t.d=h; return t;
    }

    static Game::Task pathTask(const Tri &tr,int p,int opt) {
        int from=(opt%10000)/100, to=opt%100, q[3]={tr.a,tr.b,tr.c}, other[2],k=0;
        for (int c:q) if (c!=from) other[k++]=c;
        Game::Task t{}; t.type=opt<30000?3:4; t.player=p;
        t.a=from; t.b=other[0]; t.c=other[1]; t.d=to;
        return t;
    }

    double addPathPotential(const Game &s,int p,int a,int b) const {
        Game h=s; h.addEdge(a,b);
        int e=1-p; double value=0;
        for (int c:s.nb[a]) if (c!=b && s.adjacent(b,c)) {
            bool inside=false;
            for (int z=0;z<s.n;z++) if (h.inside(z,a,b,c)) { inside=true; break; }
            if (inside) continue;
            int mine=(h.nodeOwner(a)==p)+(h.nodeOwner(b)==p)+(h.nodeOwner(c)==p);
            int theirs=(h.nodeOwner(a)==e)+(h.nodeOwner(b)==e)+(h.nodeOwner(c)==e);
            value+=W_CORNER*(mine*mine-theirs*theirs);
            if (mine==3) value+=0.6*W_TRI;
            if (theirs==3) value-=0.6*W_TRI;
        }
        double route[2]={0,0};
        int nearest[2][NODE_COUNT],toA[2],toB[2];
        for (int q=0;q<2;q++) {
            toA[q]=toB[q]=NODE_COUNT;
            for (int x=0;x<s.n;x++) nearest[q][x]=NODE_COUNT;
            for (int u=0;u<s.n;u++) if (s.units[q][u]>0) {
                toA[q]=min(toA[q],hops[u][a]); toB[q]=min(toB[q],hops[u][b]);
                for (int x=0;x<s.n;x++) nearest[q][x]=min(nearest[q][x],hops[u][x]);
            }
        }
        for (const Tri &t:s.tri) for (int q=0;q<2;q++) if (t.owner!=q && t.can[q])
            for (int x:{t.a,t.b,t.c}) if (s.nodeOwner(x)!=q && nearest[q][x]<NODE_COUNT) {
                int after=min(nearest[q][x],min(toA[q]+1+hops[b][x],toB[q]+1+hops[a][x]));
                if (after<nearest[q][x]) route[q]+=exp(-0.58*after)-exp(-0.58*nearest[q][x]);
            }
        value+=4.0*max(0.5,W_ROUTE)*(route[p]-route[e]);
        return W_PATH*value;
    }

    double removePathPotential(const Game &s,int p,int a,int b) const {
        int e=1-p; double value=0;
        for (const Tri &t:s.tri) {
            bool uses=(t.a==a||t.b==a||t.c==a) && (t.a==b||t.b==b||t.c==b);
            if (!uses) continue;
            if (t.owner==e) value+=W_TRI;
            else if (t.owner==p) value-=W_TRI;
            else {
                int mine=(s.nodeOwner(t.a)==p)+(s.nodeOwner(t.b)==p)+(s.nodeOwner(t.c)==p);
                int theirs=(s.nodeOwner(t.a)==e)+(s.nodeOwner(t.b)==e)+(s.nodeOwner(t.c)==e);
                value+=0.2*W_CORNER*(theirs*theirs-mine*mine);
            }
        }
        return W_PATH*value;
    }

    vector<int> pathOptions(int p,int ti) const {
        vector<pair<double,int>> scored;
        if (!S_PATHS || g.league<3 || ti<0 || ti>=(int)g.tri.size()) return {};
        const Tri &t=g.tri[ti];
        if (!g.canUse(t,p,1)) return {};
        for (int c:{t.a,t.b,t.c}) {
            if (c<(int)legalPathEnds.size()) for (int x:legalPathEnds[c]) {
                if (g.triHasNode(t,x)) continue;
                double v=addPathScores[p][c][x];
                if (v>0) scored.push_back({v,addPathOpt(c,x)});
            }
            for (int x:g.nb[c]) if (!g.triHasNode(t,x)) {
                double v=removePathPotential(g,p,c,x);
                if (v>0) scored.push_back({v,removePathOpt(c,x)});
            }
        }
        stable_sort(scored.begin(),scored.end(),[](auto a,auto b){return a.first>b.first;});
        vector<int> out; set<int> seen;
        int limit=max(0,min(8,PATH_OPTS));
        if (!limit) return out;
        for (auto x:scored) if (seen.insert(x.second).second) {
            out.push_back(x.second); if ((int)out.size()>=limit) break;
        }
        return out;
    }

    void makeVars() {
        vars.clear(); unitAt.assign(g.n,{}); triVar.assign(g.tri.size(),-1);
        for (int h=0;h<g.n;h++) for (int k=0;k<g.rem[0][h];k++) {
            Var v; v.kind=0; v.source=h; v.opts.push_back(h);
            for (int w:g.nb[h]) v.opts.push_back(w);
            unitAt[h].push_back((int)vars.size()); vars.push_back(std::move(v));
        }
        bool spawnWindow=turnNo<=200-SPAWN_END;
        for (int i=0;i<(int)g.tri.size();i++) {
            const Tri &t=g.tri[i];
            if (!g.canUse(t,0,0)) continue;
            Var v; v.kind=1; v.tri=i; v.opts.push_back(-1);
            if (spawnWindow) for (int c:{t.a,t.b,t.c}) v.opts.push_back(c);
            if (g.canUse(t,0,1)) {
                vector<pair<int,int>> targets;
                for (int h=0;h<g.n;h++) if (g.units[1][h]>0 && g.triHasNeighbor(t,h)) {
                    int value=3*g.units[1][h];
                    for (const Tri &u:g.tri) if (u.owner==1 && (u.a==h||u.b==h||u.c==h)) value+=4;
                    for (const Tri &u:g.tri) if (u.owner==0 && (u.a==h||u.b==h||u.c==h)) value+=2;
                    targets.push_back({value,h});
                }
                stable_sort(targets.begin(),targets.end(),[](auto a,auto b){return a.first>b.first;});
                if (targets.size()>5) targets.resize(5);
                for (auto x:targets) v.opts.push_back(1000+x.second);
                for (int x:pathOptions(0,i)) v.opts.push_back(x);
            }
            triVar[i]=(int)vars.size(); vars.push_back(std::move(v));
        }
    }

    int optionFor(int vi,int value) const {
        if (vi<0) return -1;
        for (int k=0;k<(int)vars[vi].opts.size();k++) if (vars[vi].opts[k]==value) return k;
        return -1;
    }
    int firstStep(int src,int target,const vector<vector<int>> &d) const {
        if (src==target) return src;
        int best=-1;
        for (int w:g.nb[src]) if (d[w][target]<d[src][target] &&
            (best<0 || d[w][target]<d[best][target] ||
             (d[w][target]==d[best][target] && g.units[1][w]<g.units[1][best]))) best=w;
        return best;
    }

    // A stack is threatened if every adjacent house can be given an enemy
    // majority next turn. This follows the engine's one-step movement and
    // surround rule, so it prices imminent captures before they happen.
    int threatenedUnits(const Game &s,int p) const {
        int e=1-p,total=0;
        for (int h=0;h<s.n;h++) if (s.units[p][h]>0 && !s.nb[h].empty()) {
            bool all=true;
            for (int w:s.nb[h]) {
                if (s.units[e][w]>s.units[p][w]) continue;
                int need=s.units[p][w]-s.units[e][w]+1, available=0;
                for (int z:s.nb[w]) available+=s.units[e][z];
                if (available<need) { all=false; break; }
            }
            if (all) total+=s.units[p][h];
        }
        return total;
    }

    int threatenedUnitsFlow(const Game &s,int p) const {
        int e=1-p,total=0,enemyTotal=s.totalUnits(e);
        for (int h=0;h<s.n;h++) if (s.units[p][h]>0 && !s.nb[h].empty()) {
            const vector<int> &ring=s.nb[h]; int needTotal=0;
            for (int w:ring) needTotal+=s.units[p][w]+1;
            if (needTotal>enemyTotal) continue;
            int source=0,loc0=1,target0=loc0+s.n,sink=target0+(int)ring.size(),nv=sink+1;
            struct Edge { int to,rev,cap; };
            vector<vector<Edge>> net(nv);
            auto add=[&](int a,int b,int c) {
                Edge x{b,(int)net[b].size(),c},y{a,(int)net[a].size(),0};
                net[a].push_back(x); net[b].push_back(y);
            };
            for (int z=0;z<s.n;z++) if (s.units[e][z]>0) {
                add(source,loc0+z,s.units[e][z]);
                for (int k=0;k<(int)ring.size();k++) if (z==ring[k] || s.adjacent(z,ring[k]))
                    add(loc0+z,target0+k,enemyTotal);
            }
            for (int k=0;k<(int)ring.size();k++) add(target0+k,sink,s.units[p][ring[k]]+1);
            int flow=0; vector<int> level(nv),it(nv);
            while (flow<needTotal) {
                fill(level.begin(),level.end(),-1); level[source]=0; vector<int> q{source};
                for (size_t i=0;i<q.size();i++) for (const Edge &x:net[q[i]])
                    if (x.cap>0 && level[x.to]<0) level[x.to]=level[q[i]]+1,q.push_back(x.to);
                if (level[sink]<0) break;
                fill(it.begin(),it.end(),0);
                function<int(int,int)> dfs=[&](int v,int f)->int {
                    if (v==sink) return f;
                    for (int &i=it[v];i<(int)net[v].size();i++) {
                        Edge &x=net[v][i]; if (x.cap<=0 || level[x.to]!=level[v]+1) continue;
                        int d=dfs(x.to,min(f,x.cap)); if (!d) continue;
                        x.cap-=d; net[x.to][x.rev].cap+=d; return d;
                    }
                    return 0;
                };
                int d; while (flow<needTotal && (d=dfs(source,needTotal-flow))>0) flow+=d;
            }
            if (flow==needTotal) total+=s.units[p][h];
        }
        return total;
    }

    // Seed search with a set of whole capture campaigns. A corner already
    // assigned for one triangle is shared with every other triangle using it;
    // each unit can only be assigned once, and one guard stays on owned income.
    void seedCampaigns() {
        int total=g.totalUnits(0);
        if (turnNo<=200-SPAWN_END && total<SPAWN_CAP) {
            for (int i=0;i<(int)g.tri.size() && total<SPAWN_CAP;i++) if (triVar[i]>=0) {
                const Tri &t=g.tri[i];
                int best=t.a, bv=INT_MIN;
                for (int c:{t.a,t.b,t.c}) {
                    int free=0, enemy=0;
                    for (int w:g.nb[c]) if (!g.triHasNode(t,w)) { free+=g.units[0][w]==0 && g.units[1][w]==0; enemy+=g.units[1][w]>g.units[0][w]; }
                    int score=2*free-3*enemy-g.units[0][c];
                    if (score>bv) bv=score,best=c;
                }
                int o=optionFor(triVar[i],best);
                if (o>=0) { vars[triVar[i]].cur=o; ++total; }
            }
        }

        vector<vector<int>> d(g.n);
        for (int s=0;s<g.n;s++) d[s]=g.bfs(s);
        vector<int> keep(g.n,0), free(g.n,0);
        vector<char> ownCorner(g.n,0), resetCorner(g.n,0);
        for (const Tri &t:g.tri) if (t.owner==0) for (int c:{t.a,t.b,t.c}) ownCorner[c]=1;
        for (const Tri &t:g.tri) if (t.owner==-1 && !t.can[0]) for (int c:{t.a,t.b,t.c}) resetCorner[c]=1;
        for (const Tri &t:g.tri) if (t.owner==0) for (int c:{t.a,t.b,t.c}) {
            int guard=1;
            int threat=g.units[1][c];
            for (int w:g.nb[c]) threat=max(threat,g.units[1][w]);
            if (threat>0) guard=max(guard,threat+1);
            keep[c]=max(keep[c],min(g.units[0][c],guard));
        }
        for (int h=0;h<g.n;h++) free[h]=max(0,g.units[0][h]-keep[h]);

        // Clear reset triangles as a single engine phase: leaving every corner
        // lets the engine restore capture eligibility at the end of this turn.
        for (int h=0;h<g.n;h++) if (resetCorner[h] && !ownCorner[h]) {
            for (int vi:unitAt[h]) {
                if (free[h]<=0) break;
                int dest=-1, best=-100000;
                for (int w:g.nb[h]) if (!resetCorner[w] && g.units[1][w]==0) {
                    int pressure=0; for (const Tri &t:g.tri) if (t.owner!=0 && (t.a==w||t.b==w||t.c==w)) pressure+=2;
                    int sc=pressure-3*g.units[0][w]-g.units[1][w];
                    if (sc>best) best=sc,dest=w;
                }
                int firstFree=g.units[0][h]-free[h];
                if (dest>=0 && vi>=unitAt[h][firstFree]) {
                    int oi=optionFor(vi,dest); if (oi>=0) { vars[vi].cur=oi; --free[h]; }
                }
            }
        }

        vector<int> assigned(g.n,0);
        vector<char> done(g.tri.size(),0);
        int limit=min(12,(int)g.tri.size());
        for (int step=0;step<limit;step++) {
            int bt=-1; double bs=0;
            for (int ti=0;ti<(int)g.tri.size();ti++) {
                const Tri &t=g.tri[ti];
                if (done[ti] || t.owner==0 || !t.can[0]) continue;
                vector<int> temp=free; int cost=0, far=0, units=0; bool ok=true;
                int corners[3]={t.a,t.b,t.c};
                for (int k=0;k<3;k++) {
                    int c=corners[k];
                    if (g.nodeOwner(c)==0) continue;
                    int need=max(0,max(1,g.units[1][c]-g.units[0][c]+1)-assigned[c]);
                    for (int n=0;n<need;n++) {
                        int src=-1, bd=NODE_COUNT+1;
                        for (int s=0;s<g.n;s++) if (temp[s]>0 && d[s][c]<bd) bd=d[s][c],src=s;
                        if (src<0 || bd>=NODE_COUNT) { ok=false; break; }
                        --temp[src]; ++units; cost+=bd; far=max(far,bd);
                    }
                    if (!ok) break;
                }
                if (!ok) continue;
                double value=(t.owner==1?1.6:1.0);
                int shared=0; for (int c:corners) shared+=assigned[c]>0;
                value*=1.0+0.25*shared;
                double score=value/(1.0+far+0.28*cost+0.35*units);
                if (score>bs) { bs=score; bt=ti; }
            }
            if (bt<0) break;
            done[bt]=1;
            const Tri &t=g.tri[bt]; int corners[3]={t.a,t.b,t.c};
            for (int k=0;k<3;k++) {
                int c=corners[k];
                if (g.nodeOwner(c)==0) continue;
                int need=max(1,g.units[1][c]-g.units[0][c]+1)-assigned[c];
                need=max(0,need);
                while (need>0) {
                    int src=-1, bd=NODE_COUNT+1;
                    for (int s=0;s<g.n;s++) if (free[s]>0 && d[s][c]<bd) bd=d[s][c],src=s;
                    if (src<0 || bd>=NODE_COUNT) break;
                    int take=min(need,free[src]); int hop=firstStep(src,c,d);
                    if (hop<0) break;
                    if (hop!=src) {
                        int firstFree=g.units[0][src]-free[src];
                        for (int k=firstFree;k<(int)unitAt[src].size() && take>0;k++) {
                            int vi=unitAt[src][k];
                            int oi=optionFor(vi,hop); if (oi>=0) { vars[vi].cur=oi; --take; --free[src]; --need; ++assigned[c]; }
                        }
                    } else {
                        int amount=min(need,free[src]); free[src]-=amount; need-=amount; assigned[c]+=amount;
                    }
                }
            }
        }
    }

    vector<Game::Task> build() const {
        vector<Game::Task> out; int moveCount[NODE_COUNT][NODE_COUNT]={};
        for (const Var &v:vars) {
            int x=v.opts[v.cur];
            if (v.kind==0) { if (x!=v.source) ++moveCount[v.source][x]; continue; }
            if (x<0) continue;
            const Tri &t=g.tri[v.tri];
            if (x<1000) out.push_back(spawnTask(t,0,x));
            else if (x<20000) out.push_back(attackTask(t,0,x-1000));
            else {
                Game::Task q=pathTask(t,0,x);
                if (q.type==3) q.cost=g.dist2(q.a,q.d);
                out.push_back(q);
            }
        }
        for (int a=0;a<g.n;a++) for (int b=0;b<g.n;b++) if (moveCount[a][b]) out.push_back(moveTask(0,a,b,moveCount[a][b]));
        return out;
    }

    void loadSeed(const vector<Game::Task> &tasks) {
        for (Var &v:vars) v.cur=0;
        vector<char> used(vars.size(),0);
        for (const Game::Task &t:tasks) {
            if (t.type==1) {
                int left=t.d;
                for (int vi:unitAt[t.a]) if (!used[vi] && left>0) {
                    int dest=t.b;
                    if (dest!=t.a && optionFor(vi,dest)<0 && dest>=0 && dest<g.n)
                        dest=firstStep(t.a,dest,hops);
                    int oi=optionFor(vi,dest);
                    if (oi>=0) { vars[vi].cur=oi; used[vi]=1; --left; }
                }
            } else if (t.type==2 || t.type==0 || t.type==3 || t.type==4) {
                int ti=-1;
                for (int i=0;i<(int)g.tri.size();i++) {
                    const Tri &u=g.tri[i];
                    if ((u.a==t.a||u.b==t.a||u.c==t.a) &&
                        (u.a==t.b||u.b==t.b||u.c==t.b) &&
                        (u.a==t.c||u.b==t.c||u.c==t.c)) { ti=i; break; }
                }
                if (ti<0 || triVar[ti]<0) continue;
                int choice=t.type==2?t.a:t.type==0?1000+t.d:t.type==3?addPathOpt(t.a,t.d):removePathOpt(t.a,t.d);
                int oi=optionFor(triVar[ti],choice);
                if (oi>=0) vars[triVar[ti]].cur=oi;
            }
        }
    }

    double evaluate(const Game &s,bool topologyChanged=false) const {
        int left=max(0,200-turnNo), ntri=(int)s.tri.size();
        int ot[2]={s.ownedTris(0),s.ownedTris(1)}, un[2]={s.totalUnits(0),s.totalUnits(1)};
        const double WIN=1000000.0;
        if (ot[0]*5>=ntri*4 || (un[1]==0 && ot[1]==0)) return WIN+s.score[0]-s.score[1];
        if (ot[1]*5>=ntri*4 || (un[0]==0 && ot[0]==0)) return -WIN+s.score[0]-s.score[1];
        double late=min(1.0,left/30.0);
        double v=W_SCORE*(s.score[0]-s.score[1]);
        v+=min(W_TRI,(double)left)*(ot[0]-ot[1]);
        v+=W_UNIT*late*(un[0]-un[1]);
        int own[NODE_COUNT], houses=0;
        for (int h=0;h<s.n;h++) { own[h]=s.nodeOwner(h); houses+=own[h]==0?1:own[h]==1?-1:0; }
        v+=W_HOUSE*houses;
        for (int ti=0;ti<ntri;ti++) {
            const Tri &t=s.tri[ti];
            int k0=(own[t.a]==0)+(own[t.b]==0)+(own[t.c]==0);
            int k1=(own[t.a]==1)+(own[t.b]==1)+(own[t.c]==1);
            double mult=t.owner==1?1.35:1.0;
            if (t.owner!=0 && t.can[0]) v+=W_CORNER*mult*k0*k0;
            if (t.owner!=1 && t.can[1]) v-=W_CORNER*mult*k1*k1;
            if (blockedAtStart.count(triKey(t)) && t.owner==-1 && !t.can[0]) v-=W_BLOCKED*late;
        }
        for (int h=0;h<s.n;h++) {
            int a=s.units[0][h], b=s.units[1][h];
            v-=W_STACK*max(0,a-1); v+=W_STACK*max(0,b-1);
        }
        if (S_THREAT) {
            auto threats=[&](int p) { return S_FLOW_THREAT?threatenedUnitsFlow(s,p):threatenedUnits(s,p); };
            v-=W_RISK*late*threats(0);
            v+=W_RISK*late*threats(1);
        }
        // An intact enemy triangle can remove one adjacent stack before our
        // movement commands resolve. Price its best available target directly.
        for (const Tri &t:s.tri) if (t.owner==1 && t.initialOwner==1 && s.canUse(t,1,1)) {
            int threat=0;
            for (int h=0;h<s.n;h++) if (s.units[0][h]>0 && s.triHasNeighbor(t,h)) {
                int value=s.units[0][h];
                for (const Tri &u:s.tri) if (u.owner==0 && (u.a==h||u.b==h||u.c==h)) value+=2;
                threat=max(threat,value);
            }
            v-=W_ATTACK_THREAT*late*threat;
        }
        // Distance-weighted fronts let the search compare preparation for a
        // capture against static unit and score values without rewarding every
        // unrelated corner equally.
        vector<vector<int>> pathHops;
        const vector<vector<int>> *distances=&hops;
        if (topologyChanged) { pathHops.assign(s.n,{}); for (int x=0;x<s.n;x++) pathHops[x]=s.bfs(x); distances=&pathHops; }
        const auto &dist=*distances;
        double front[2]={0,0}; vector<double> campaigns[2];
        for (const Tri &t:s.tri) {
            if (t.owner==0||t.owner==1) continue;
            for (int p=0;p<2;p++) {
                if (!t.can[p]) continue;
                int c[3]={t.a,t.b,t.c}, ownCount=0; double approach=0;
                for (int x:c) {
                    if (own[x]==p) { ++ownCount; continue; }
                    int best=NODE_COUNT;
                    for (int u=0;u<s.n;u++) if (s.units[p][u]>0) best=min(best,dist[u][x]);
                    if (best<NODE_COUNT) approach+=exp(-0.58*best);
                }
                double value=(p==0?1.0:1.0)*(0.45*ownCount+0.55*ownCount*ownCount)+0.45*approach;
                if (t.owner==1-p) value*=1.25;
                front[p]=max(front[p],value); campaigns[p].push_back(value);
            }
        }
        if (S_MULTI_FRONT) {
            for (int p=0;p<2;p++) {
                sort(campaigns[p].begin(),campaigns[p].end(),greater<double>());
                front[p]=0;
                const double discount[4]={1.0,0.55,0.30,0.15};
                for (int i=0;i<(int)campaigns[p].size()&&i<4;i++) front[p]+=discount[i]*campaigns[p][i];
            }
        }
        v+=W_ROUTE*(front[0]-front[1]);
        return v;
    }

    double scoreAgainst(const vector<Game::Task> &mine,const vector<vector<Game::Task>> &responses) const {
        if (responses.empty()) { Game h=g; h.runTasks(mine); while(h.finalizeTurn()){} bool tc=false; for (auto &t:mine) tc|=t.type>=3; return evaluate(h,tc); }
        double sum=0,worst=1e100;
        for (const auto &reply:responses) {
            Game h=g; vector<Game::Task> all=mine; all.insert(all.end(),reply.begin(),reply.end());
            h.runTasks(std::move(all)); while(h.finalizeTurn()){}
            bool topologyChanged=false;
            for (const auto &t:mine) topologyChanged|=t.type>=3;
            for (const auto &t:reply) topologyChanged|=t.type>=3;
            double x=evaluate(h,topologyChanged); sum+=x; worst=min(worst,x);
        }
        double avg=sum/responses.size();
        return (1.0-W_OPP_WORST)*avg+W_OPP_WORST*worst;
    }

    vector<Game::Task> bestPathReply() const {
        if (!S_PATH_REPLY || !S_PATHS || g.league<3) return {};
        Game::Task bestTask{}; bool found=false; double worst=1e100;
        for (int ti=0;ti<(int)g.tri.size();ti++) {
            const Tri &t=g.tri[ti];
            if (!g.canUse(t,1,1)) continue;
            for (int opt:pathOptions(1,ti)) {
                Game::Task q=pathTask(t,1,opt);
                if (q.type==3) q.cost=g.dist2(q.a,q.d);
                Game h=g; h.runTasks({q}); while(h.finalizeTurn()){}
                double value=evaluate(h,true);
                if (value<worst) { worst=value; bestTask=q; found=true; }
            }
        }
        return found?vector<Game::Task>{bestTask}:vector<Game::Task>{};
    }

    vector<vector<pair<int,int>>> surroundMacros() const {
        vector<vector<pair<int,int>>> out;
        for (int e=0;e<g.n;e++) if (g.units[1][e]>0 && !g.nb[e].empty()) {
            vector<pair<int,int>> macro; bool ok=true;
            for (int h:g.nb[e]) {
                int deficit=max(0,g.units[1][h]+1-g.units[0][h]);
                if (!deficit) continue;
                for (int vi=0;vi<(int)vars.size() && deficit>0;vi++) {
                    const Var &v=vars[vi]; if (v.kind!=0 || v.source==h) continue;
                    bool already=false; for (int q:g.nb[e]) if (vars[vi].opts[vars[vi].cur]==q) already=true;
                    if (already) continue;
                    int oi=optionFor(vi,h); if (oi>=0) { macro.push_back({vi,oi}); --deficit; }
                }
                if (deficit>0) { ok=false; break; }
            }
            if (ok && !macro.empty()) out.push_back(std::move(macro));
        }
        return out;
    }

    vector<vector<pair<int,int>>> defenceMacros() const {
        int after[NODE_COUNT]={};
        for (const Var &v:vars) if (v.kind==0) ++after[v.opts[v.cur]];
        vector<pair<int,vector<pair<int,int>>>> ranked;
        for (int h=0;h<g.n;h++) if (after[h]>0 && !g.nb[h].empty()) {
            bool threatened=true;
            for (int w:g.nb[h]) {
                if (g.units[1][w]>after[w]) continue;
                int need=after[w]-g.units[1][w]+1, available=0;
                for (int z:g.nb[w]) available+=g.units[1][z];
                if (available<need) { threatened=false; break; }
            }
            if (!threatened) continue;
            int risk=after[h];
            for (const Tri &t:g.tri) if (t.owner==0 && (t.a==h||t.b==h||t.c==h)) risk+=3;

            // Escape the threatened house. Every unit currently assigned
            // there must have a one-hop option to the selected exit.
            for (int x:g.nb[h]) {
                vector<pair<int,int>> m; bool ok=true;
                for (int vi=0;vi<(int)vars.size();vi++) {
                    const Var &v=vars[vi];
                    if (v.kind!=0 || v.opts[v.cur]!=h) continue;
                    int oi=optionFor(vi,x);
                    if (oi<0) { ok=false; break; }
                    m.push_back({vi,oi});
                }
                if (ok && !m.empty()) ranked.push_back({risk*100+20,std::move(m)});
            }

            // Reinforce a weak perimeter house beyond the opponent's
            // one-step arrival capacity. Avoid pulling from this same ring.
            for (int w:g.nb[h]) {
                int available=0;
                for (int z:g.nb[w]) available+=g.units[1][z];
                int deficit=g.units[1][w]+available-after[w];
                if (deficit<=0) continue;
                vector<pair<int,int>> m;
                for (int vi=0;vi<(int)vars.size() && deficit>0;vi++) {
                    const Var &v=vars[vi];
                    if (v.kind!=0 || v.opts[v.cur]==w || v.opts[v.cur]==h) continue;
                    bool ring=false; for (int x:g.nb[h]) if (v.opts[v.cur]==x) ring=true;
                    if (ring) continue;
                    int oi=optionFor(vi,w);
                    if (oi>=0) { m.push_back({vi,oi}); --deficit; }
                }
                if (deficit==0 && !m.empty()) ranked.push_back({risk*100+10,std::move(m)});
            }
        }
        stable_sort(ranked.begin(),ranked.end(),[](const auto &a,const auto &b){return a.first>b.first;});
        vector<vector<pair<int,int>>> out;
        for (auto &x:ranked) {
            out.push_back(std::move(x.second));
            if (out.size()>=8) break;
        }
        return out;
    }

    string emit(const vector<Game::Task> &ts) const {
        string out;
        for (const auto &t:ts) {
            if (!out.empty()) out+=';';
            if (t.type==0) out+="ATTACK "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.c)+" "+to_string(t.d);
            else if (t.type==1) out+="MOVE "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.d);
            else if (t.type==2) out+="SPAWN "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.c);
            else if (t.type==3 || t.type==4) out+=string(t.type==3?"ADD_PATH ":"REMOVE_PATH ")+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.c)+" "+to_string(t.d);
        }
        return out.empty()?"WAIT":out;
    }

    string turn(istream &in) override {
        if (!readTurn(in,g,first)) return "";
        first=false; ++turnNo;
        blockedAtStart.clear();
        for (const Tri &t:g.tri) if (t.owner==-1 && !t.can[0]) blockedAtStart.insert(triKey(t));
        hops.assign(g.n,{}); for (int x=0;x<g.n;x++) hops[x]=g.bfs(x);
        legalPathEnds.assign(g.n,{});
        memset(addPathScores,0,sizeof addPathScores);
        if (S_PATHS && g.league>=3) for (int a=0;a<g.n;a++) for (int b=a+1;b<g.n;b++)
            if (!g.adjacent(a,b) && !g.blocked(a,b)) {
                legalPathEnds[a].push_back(b); legalPathEnds[b].push_back(a);
                for (int p=0;p<2;p++) addPathScores[p][a][b]=addPathScores[p][b][a]=addPathPotential(g,p,a,b);
            }
        makeVars();
        seedCampaigns();

        vector<vector<Game::Task>> responses;
        Game growState=g;
        responses.push_back(growth::growthTasks(growState,1,growthModel,turnNo,turnNo==1));
        vector<Game::Task> topReply=topModel.plan(g,1,turnNo,max(1,PREDICT_EVALS),rng);
        responses.push_back(std::move(topReply));
        vector<Game::Task> pathReply=bestPathReply();
        if (!pathReply.empty()) responses.push_back(std::move(pathReply));

        Budget budget;
        double speed=max(1,SPEEDUP);
        budget.start((turnNo==1?FIRST_TURN_MS:BUDGET_MS)/speed,ITERS>0?(long)ITERS*max(1,EPI):0);
        vector<int> bestChoice(vars.size());
        vector<Game::Task> current=build();
        double best=scoreAgainst(current,responses);
        for (int i=0;i<(int)vars.size();i++) bestChoice[i]=vars[i].cur;
        if (S_GROWTH_SEED) {
            Game seedState=g;
            vector<Game::Task> growthSeed=growth::growthTasks(seedState,0,growthSeedModel,turnNo,turnNo==1);
            loadSeed(growthSeed);
            current=build();
            double seedScore=scoreAgainst(current,responses);
            if (seedScore>best) {
                best=seedScore;
                for (int i=0;i<(int)vars.size();i++) bestChoice[i]=vars[i].cur;
            }
            for (int i=0;i<(int)vars.size();i++) vars[i].cur=bestChoice[i];
        }
        double currentScore=best;
        vector<int> order(vars.size()); iota(order.begin(),order.end(),0);
        int stagnant=0;
        while (!vars.empty() && budget.more()) {
            shuffle(order.begin(),order.end(),rng);
            bool improved=false;
            for (int vi:order) {
                if (!budget.more()) break;
                int original=vars[vi].cur, chosen=original;
                double local=currentScore;
                vector<int> opts(vars[vi].opts.size()); iota(opts.begin(),opts.end(),0);
                shuffle(opts.begin(),opts.end(),rng);
                for (int oi:opts) {
                    if (oi==original || !budget.more()) continue;
                    vars[vi].cur=oi;
                    double value=scoreAgainst(build(),responses);
                    if (value>local+1e-7) { local=value; chosen=oi; }
                }
                vars[vi].cur=chosen;
                if (chosen!=original) {
                    currentScore=local; improved=true;
                    if (local>best+1e-7) { best=local; for (int i=0;i<(int)vars.size();i++) bestChoice[i]=vars[i].cur; }
                }
                if (!budget.more()) break;
            }
            if (improved) stagnant=0; else ++stagnant;
            if (stagnant>=2 && budget.more()) {
                for (int i=0;i<(int)vars.size();i++) vars[i].cur=bestChoice[i];
                auto macros=S_DEFENCE?defenceMacros():vector<vector<pair<int,int>>>{};
                auto attacks=surroundMacros();
                for (auto &m:attacks) if (macros.size()<12) macros.push_back(std::move(m));
                bool accepted=false;
                for (auto &m:macros) {
                    if (!budget.more()) break;
                    vector<int> save(vars.size()); for (int i=0;i<(int)vars.size();i++) save[i]=vars[i].cur;
                    for (auto x:m) vars[x.first].cur=x.second;
                    double value=scoreAgainst(build(),responses);
                    if (value>best+1e-7) {
                        best=value; currentScore=value; accepted=true;
                        for (int i=0;i<(int)vars.size();i++) bestChoice[i]=vars[i].cur;
                    } else for (int i=0;i<(int)vars.size();i++) vars[i].cur=save[i];
                }
                if (!accepted && !vars.empty()) {
                    for (int i=0;i<(int)vars.size();i++) vars[i].cur=bestChoice[i];
                    int kicks=min(3,(int)vars.size());
                    for (int k=0;k<kicks;k++) {
                        int vi=rng()%vars.size();
                        if (vars[vi].opts.size()>1) vars[vi].cur=rng()%vars[vi].opts.size();
                    }
                    double value=scoreAgainst(build(),responses);
                    if (value>best+1e-7) { best=value; currentScore=value; for (int i=0;i<(int)vars.size();i++) bestChoice[i]=vars[i].cur; }
                    else { for (int i=0;i<(int)vars.size();i++) vars[i].cur=bestChoice[i]; currentScore=best; }
                }
                stagnant=0;
            }
        }
        for (int i=0;i<(int)vars.size();i++) vars[i].cur=bestChoice[i];
        return emit(build());
    }
};
}

BOT_MAIN("frontier_planner_v2",frontier_planner_v2::Bot,F2_PARAMS)
#undef F2_PARAMS
#undef X
