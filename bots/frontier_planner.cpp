// Frontier planner: turn-level economic control search.
// It scores the actual result of legal task sequences, then adds one-step
// moves only when they improve a symmetric position estimate. Spawning is
// evaluated together with clearing the triangle so production never silently
// strands the income source.
#include "api.h"

#define X(name, def) #name "=" #def " "
#define PLANNER_PARAMS \
    X(W_INCOME, 10.0)   /* score and future value of holding triangles */ \
    X(W_UNIT_COST, 1.8) /* stack crowding cost */ \
    X(W_ROUTE, 1.2)     /* value of useful distance reduction */ \
    X(W_PROGRESS, 2.0)  /* value of advancing our capture fronts */ \
    X(W_CONTEST, 1.5)   /* value of stopping enemy capture fronts */ \
    X(W_EXPOSURE, 1.0)  /* penalty for units exposed to a surround */ \
    X(W_RETAIN, 2.0)    /* value of keeping triangles recapturable */ \
    X(W_SPAWN, 1.0)     /* future value of a new unit */ \
    X(W_ATTACK, 1.0)    /* value of removing enemy units */

namespace frontier_planner {
struct Bot : BotBase {
    Game g;
    bool first = true;
    int turnNo = 0;
    double W_INCOME=10.0, W_UNIT_COST=1.8, W_ROUTE=1.2, W_PROGRESS=2.0;
    double W_CONTEST=1.5, W_EXPOSURE=1.0, W_RETAIN=2.0, W_SPAWN=1.0, W_ATTACK=1.0;

    explicit Bot(const ParamGet &get) {
#define READ_WEIGHT(name) if (const char *p=get(#name)) name=atof(p)
        READ_WEIGHT(W_INCOME); READ_WEIGHT(W_UNIT_COST); READ_WEIGHT(W_ROUTE);
        READ_WEIGHT(W_PROGRESS); READ_WEIGHT(W_CONTEST); READ_WEIGHT(W_EXPOSURE);
        READ_WEIGHT(W_RETAIN); READ_WEIGHT(W_SPAWN); READ_WEIGHT(W_ATTACK);
#undef READ_WEIGHT
    }

    static int ctl(const Game &s, int p, int v) { return s.nodeOwner(v)==p ? 1 : s.nodeOwner(v)==1-p ? -1 : 0; }
    static Game::Task moveTask(int a,int b,int amount) { Game::Task t{};t.type=1;t.player=0;t.a=a;t.b=b;t.d=amount;return t; }
    static Game::Task spawnTask(const Tri &t,int v) {
        int c[3]={t.a,t.b,t.c},k=v==t.a?0:v==t.b?1:2;
        Game::Task a{};a.type=2;a.player=0;a.a=c[k];a.b=c[(k+1)%3];a.c=c[(k+2)%3];return a;
    }
    static Game::Task attackTask(const Tri &t,int v) {
        Game::Task a{};a.type=0;a.player=0;a.a=t.a;a.b=t.b;a.c=t.c;a.d=v;return a;
    }

    vector<vector<int>> distances() const {
        vector<vector<int>> d(g.n);
        for(int v=0;v<g.n;v++)d[v]=g.bfs(v);
        return d;
    }

    double evaluate(Game s, const vector<Game::Task> &actions, const vector<vector<int>> &d) const {
        s.runTasks(actions);
        while(s.finalizeTurn()){}
        double late=min(1.0,max(0.0,(201.0-turnNo)/35.0));
        int moved=0;for(const auto&t:actions)if(t.type==1)moved+=t.d;
        double v=W_INCOME*(s.score[0]-s.score[1]);
        v-=0.10*W_ROUTE*moved;
        int owned[2]={s.ownedTris(0),s.ownedTris(1)};
        v+=W_INCOME*0.30*(owned[0]-owned[1]);
        int units[2]={s.totalUnits(0),s.totalUnits(1)};
        v+=(W_SPAWN*W_INCOME*1.35*late + W_ATTACK*W_INCOME*0.18)*(units[0]-units[1]);

        // Penalize crowding, while retaining a small value for reinforced sites.
        for(int x=0;x<s.n;x++)v+=W_UNIT_COST*0.45*(max(0,s.units[1][x]-1)-max(0,s.units[0][x]-1));
        for(int x=0;x<s.n;x++) {
            int owner=s.nodeOwner(x);
            if(owner==0)v+=0.16*W_PROGRESS;
            else if(owner==1)v-=0.16*W_CONTEST;
            if(s.units[0][x]<=0||s.nb[x].empty())continue;
            int threatened=0;
            for(int w:s.nb[x]) {
                if(s.units[1][w]>s.units[0][w]){threatened++;continue;}
                int reachable=s.units[1][w];
                for(int z:s.nb[w])if(z!=x)reachable+=s.units[1][z];
                if(reachable>s.units[0][w])threatened++;
            }
            int degree=s.nb[x].size();
            if(threatened>=degree)v-=W_EXPOSURE*late*5.0*s.units[0][x];
            else if(threatened+1>=degree)v-=W_EXPOSURE*late*1.2*s.units[0][x];
        }

        // Triangles are the economy. Give partial credit to viable fronts,
        // with a smooth distance gradient so units move before capture is certain.
        double front[2]={0,0};
        double locked[2]={0,0};
        for(const Tri &t:s.tri) {
            int c[3]={t.a,t.b,t.c};
            if(t.owner==0||t.owner==1)continue;
            for(int p=0;p<2;p++) {
                if(!t.can[p]) {
                    // A neutral triangle we cannot recapture is a strategic lock.
                    if(p==0)locked[0]+=1;
                    else locked[1]+=1;
                    continue;
                }
                int k=0;
                for(int x:c)k+=s.nodeOwner(x)==p;
                double base=p==0?W_PROGRESS:W_CONTEST;
                double enemyBonus=(t.owner==1-p)?1.3:1.0;
                double potential=base*enemyBonus*(0.45*k+0.55*k*k);
                for(int x:c) {
                    if(s.nodeOwner(x)==p)continue;
                    int need=max(1,s.units[1-p][x]-s.units[p][x]+1);
                    double top[8]={0};int cap=min(need,8);
                    for(int src=0;src<s.n;src++)if(s.units[p][src]>0&&d[src][x]<g.n) {
                        double r=exp(-0.62*d[src][x]);
                        for(int q=0;q<min(cap,s.units[p][src]);q++)for(int j=0;j<cap;j++)if(r>top[j]){for(int z=cap-1;z>j;z--)top[z]=top[z-1];top[j]=r;break;}
                    }
                    double approach=0;for(int q=0;q<cap;q++)approach+=top[q];
                    potential+=W_ROUTE*enemyBonus*1.7*approach/max(1,need);
                }
                front[p]=max(front[p],potential);
            }
        }
        v+=front[0]-front[1]+W_RETAIN*1.25*(locked[1]-locked[0]);
        return v;
    }

    vector<Game::Task> with(const vector<Game::Task>&a,const Game::Task&b)const{auto r=a;r.push_back(b);return r;}

    string emit(const vector<Game::Task> &actions) const {
        string out;
        for(const auto&t:actions) {
            if(!out.empty())out+=';';
            if(t.type==1)out+="MOVE "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.d);
            else if(t.type==2)out+="SPAWN "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.c);
            else if(t.type==0)out+="ATTACK "+to_string(t.a)+" "+to_string(t.b)+" "+to_string(t.c)+" "+to_string(t.d);
        }
        return out.empty()?"WAIT":out;
    }

    string turn(istream &in) override {
        if(!readTurn(in,g,first))return "";
        first=false;++turnNo;
        const auto d=distances();
        vector<Game::Task> actions;
        double current=evaluate(g,actions,d);

        // Repeatedly allocate a single remaining unit to the best adjacent
        // move. The simulator rejects surrounded losses and resolves captures.
        // Rebuild the pre-finalization state each pass so no unit moves twice.
        int total=g.totalUnits(0), moveLimit=min(10,total);
        for(int step=0;step<moveLimit;step++) {
            Game pre=g;pre.runTasks(actions);
            double best=current+0.02;Game::Task choice{};bool found=false;
            for(int src=0;src<g.n;src++)if(pre.rem[0][src]>0) {
                vector<int> dest=pre.nb[src];
                stable_sort(dest.begin(),dest.end(),[&](int a,int b){
                    int ca=0,cb=0;
                    for(const auto&t:pre.tri)if(t.owner!=0){ca+=(t.a==a||t.b==a||t.c==a);cb+=(t.a==b||t.b==b||t.c==b);}
                    return ca>cb;
                });
                for(int to:dest) {
                    Game::Task m=moveTask(src,to,1);
                    auto candidate=with(actions,m);
                    double score=evaluate(g,candidate,d);
                    if(score>best){best=score;choice=m;found=true;}
                }
            }
            if(!found)break;
            actions.push_back(choice);current=best;
        }

        // Try complete pump cycles: move every unit out of the source triangle,
        // then spawn one unit back in. Enumerating the exits jointly avoids the
        // accidental lock caused by evacuating into another source corner.
        for(int pass=0;pass<g.n;pass++) {
            Game pre=g;pre.runTasks(actions);
            double best=current+0.02;vector<Game::Task> bestPlan;bool found=false;
            int considered=0;
            for(const auto&t:pre.tri)if(t.owner==0&&t.initialOwner==0&&pre.canUse(t,0,0)) {
                if(considered++>=4)break;
                int c[3]={t.a,t.b,t.c};vector<Game::Task> evac;
                function<void(int)> search=[&](int k) {
                    if(k==3) {
                        for(int spawnAt:c) {
                            auto candidate=actions;
                            candidate.insert(candidate.end(),evac.begin(),evac.end());
                            candidate.push_back(spawnTask(t,spawnAt));
                            double score=evaluate(g,candidate,d);
                            if(score>best){best=score;bestPlan=candidate;found=true;}
                        }
                        return;
                    }
                    int home=c[k], amount=pre.units[0][home];
                    if(amount==0){search(k+1);return;}
                    if(pre.rem[0][home]<amount)return; // this turn's incoming units cannot leave
                    vector<int> exits;
                    for(int w:pre.nb[home])if(w!=c[0]&&w!=c[1]&&w!=c[2]&&pre.units[1][w]<=pre.units[0][w])exits.push_back(w);
                    if(exits.empty())for(int w:pre.nb[home])if(w!=c[0]&&w!=c[1]&&w!=c[2])exits.push_back(w);
                    for(int w:exits){evac.push_back(moveTask(home,w,amount));search(k+1);evac.pop_back();}
                };
                search(0);
            }
            if(!found)break;
            actions.swap(bestPlan);current=best;
        }

        // After profitable complete pumps, consider a direct spawn only if its
        // unit value still exceeds the score and recapture cost.
        for(int pass=0;pass<g.n;pass++) {
            Game pre=g;pre.runTasks(actions);
            double best=current+0.02;Game::Task choice{};bool found=false;
            for(const auto&t:pre.tri)if(t.owner==0&&t.initialOwner==0&&pre.canUse(t,0,0))
                for(int x:{t.a,t.b,t.c}) {
                    auto candidate=with(actions,spawnTask(t,x));
                    double score=evaluate(g,candidate,d);
                    if(score>best){best=score;choice=spawnTask(t,x);found=true;}
                }
            if(!found)break;
            actions.push_back(choice);current=best;
        }

        // Compare all currently legal attacks in the exact post-move/post-spawn state.
        Game pre=g;pre.runTasks(actions);
        double best=current+0.02;Game::Task attack{};bool found=false;
        vector<pair<int,Game::Task>> attackChoices;
        for(const auto&t:pre.tri)if(t.owner==0&&t.initialOwner==0&&pre.canUse(t,0,1))
            for(int x=0;x<pre.n;x++)if(pre.units[1][x]>0&&pre.triHasNeighbor(t,x)) {
                Game::Task a=attackTask(t,x);
                int value=pre.units[1][x];
                for(const auto&q:pre.tri)if(q.owner==1&&(q.a==x||q.b==x||q.c==x))value+=3;
                attackChoices.push_back({value,a});
            }
        stable_sort(attackChoices.begin(),attackChoices.end(),[](auto&a,auto&b){return a.first>b.first;});
        if(attackChoices.size()>12)attackChoices.resize(12);
        for(const auto&item:attackChoices){double score=evaluate(g,with(actions,item.second),d);if(score>best){best=score;attack=item.second;found=true;}}
        if(found)actions.push_back(attack);
        return emit(actions);
    }
};
}

BOT_MAIN("frontier_planner",frontier_planner::Bot,PLANNER_PARAMS)
#undef PLANNER_PARAMS
#undef X
