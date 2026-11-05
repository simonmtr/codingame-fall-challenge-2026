#include "../sim/engine.h"
int main(int c, char **v) { mt19937_64 r(atoll(v[1])); Game g; g.generate(r); for (int i = 0; i < g.n; i++) { printf("%d (%d,%d) u%d/%d nb:", i, g.X[i], g.Y[i], g.units[0][i], g.units[1][i]); for (int w : g.nb[i]) printf(" %d", w); printf("\n"); } for (auto &t : g.tri) printf("T %d %d %d\n", t.a, t.b, t.c); }
