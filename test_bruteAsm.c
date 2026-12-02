#define _POSIX_C_SOURCE 199309L
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef struct { int row, col; int index; } UnknownCellInfo;
typedef struct { int neighborIndices[8]; int neighborCount; int requiredMines; } Constraint;
typedef struct { bool foundGuaranteed; int bestRow; int bestCol; double minProb; bool isFlag; } ComponentResult;

ComponentResult analyzeComponent(const UnknownCellInfo unknown[], int unknownCount,
                                 const Constraint constraints[], int constrCount,
                                 const int localToGlobal[]);

static double nowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

#define COMPONENTS 40
#define MAX_C 128

typedef struct { int n, cc; Constraint cs[MAX_C]; } Comp;

static void makeComp(Comp* c, int type, int n) {
    int mines[32], degree[32] = {0};
    for (int i = 0; i < n; i++) mines[i] = (rand() % 100) < 35;
    c->n = n; c->cc = 0;
    int want = type == 0 ? n : (type == 1 ? n / 2 : 2 * n);
    for (int k = 0; k < want && c->cc < MAX_C; k++) {
        Constraint cur; cur.neighborCount = 0; cur.requiredMines = 0;
        bool used[32] = {false};
        if (type == 0) {
            for (int d = -1; d <= 1; d++) {
                int v = k + d;
                if (v < 0 || v >= n || degree[v] >= 8) continue;
                used[v] = true; cur.neighborIndices[cur.neighborCount++] = v; cur.requiredMines += mines[v];
            }
        } else {
            int size = type == 1 ? 4 : 3 + rand() % 3;
            for (int t = 0; t < size; t++) {
                int v = rand() % n;
                if (used[v] || degree[v] >= 8) continue;
                used[v] = true; cur.neighborIndices[cur.neighborCount++] = v; cur.requiredMines += mines[v];
            }
        }
        if (cur.neighborCount == 0) continue;
        for (int t = 0; t < cur.neighborCount; t++) degree[cur.neighborIndices[t]]++;
        c->cs[c->cc++] = cur;
    }
}

static void runCase(const char* name, int type, int n) {
    static Comp comps[COMPONENTS];
    srand(2026 + type * 100 + n);
    for (int i = 0; i < COMPONENTS; i++) makeComp(&comps[i], type, n);

    UnknownCellInfo unknown[64];
    int l2g[64];
    for (int i = 0; i < 64; i++) { unknown[i].row = i / 8; unknown[i].col = i % 8; unknown[i].index = i; l2g[i] = i; }

    long checksum = 0;
    int reps = 1;
    double elapsed = 0;
    for (;;) {
        checksum = 0;
        double t0 = nowMs();
        for (int r = 0; r < reps; r++)
            for (int i = 0; i < COMPONENTS; i++) {
                ComponentResult res = analyzeComponent(unknown, comps[i].n, comps[i].cs, comps[i].cc, l2g);
                if (r == 0) checksum += (res.bestRow * 131 + res.bestCol) * 7 + res.foundGuaranteed + 3 * res.isFlag;
            }
        elapsed = nowMs() - t0;
        if (elapsed > 50.0) break;
        reps *= 2;
    }
    printf("%-14s n=%-3d  среднее=%10.3f us  контрольная сумма=%ld\n",
           name, n, elapsed * 1000.0 / (reps * COMPONENTS), checksum);
}

int main(void) {
    int ns[] = {16, 20, 24};
    for (int i = 0; i < 3; i++) runCase("цепочка",     0, ns[i]);
    for (int i = 0; i < 3; i++) runCase("разреженная", 1, ns[i]);
    for (int i = 0; i < 3; i++) runCase("смешанная",   2, ns[i]);
    return 0;
}