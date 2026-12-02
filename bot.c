#include "bot.h"
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "game.h"

#define MAX_CONSTRAINT_BUF (MAX_ROWS * MAX_COLS)
#define MAX_BRUTE_TOTAL_UNKNOWN 60
#define MAX_BRUTE_UNKNOWN 30

typedef struct {
    int row, col;
    int index;
} UnknownCellInfo;

typedef struct {
    int neighborIndices[8];
    int neighborCount;
    int requiredMines;
} Constraint;

#define MAX_COMP_CONSTRAINTS (MAX_COMPONENT_SIZE * 8)

typedef struct {
    int n;
    int varCount[MAX_COMPONENT_SIZE];
    int varCons[MAX_COMPONENT_SIZE][8];
    int remAfter[MAX_COMPONENT_SIZE][8];
    uint32_t mask[MAX_COMP_CONSTRAINTS];
    int required[MAX_COMP_CONSTRAINTS];
    int mineCounts[MAX_COMPONENT_SIZE];
    int totalValid;
} BruteState;

typedef struct {
    bool foundGuaranteed;
    int bestRow;
    int bestCol;
    double minProb;
    bool isFlag;
} ComponentResult;

bool canMakeUnsafeRandomMove(const GameBoard* board) {
    if (!board) return false;
    
    return ((double)board->revealedCount / (board->rows * board->cols)) > 0.35;
}

bool executeRandomMove(GameBoard* board, Move moves[], int moveCount) {
    if (moveCount == 0) return false;
    
    Move m = moves[rand() % moveCount];
    
    if (m.isFlag) {
        Cell* cell = getCell(board, m.row, m.col);
        if (cell && !cell->hasFlag) {
            setCellFlag(board, m.row, m.col, true);
        }
    } else {
        revealCell(board, m.row, m.col);
    }
    return true;
}

int collectUnknownAndConstraints(const GameBoard* board, UnknownCellInfo unknown[],
                                 Constraint constraints[], int* constrCount, int indexMap[MAX_ROWS][MAX_COLS]) {
    if (!board || !unknown || !constraints || !constrCount) return 0;
    
    const int rows = board->rows;
    const int cols = board->cols;
    const Cell* cells = board->cells;
    int unknownCount = 0;
    *constrCount = 0;
    
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < cols; j++) {
            indexMap[i][j] = -1;
        }
    }

    for (int i = 0; i < rows; i++) {
        const int rMin = i > 0 ? i - 1 : 0;
        const int rMax = i < rows - 1 ? i + 1 : rows - 1;
        
        for (int j = 0; j < cols; j++) {
            const Cell* cell = &cells[i * cols + j];
            if (!cell->isRevealed || cell->mineCount == 0) continue;
            
            const int cMin = j > 0 ? j - 1 : 0;
            const int cMax = j < cols - 1 ? j + 1 : cols - 1;
            
            int flags = 0;
            int nbCount = 0;
            int neighborIdx[8];
            
            for (int r = rMin; r <= rMax; r++) {
                for (int c = cMin; c <= cMax; c++) {
                    if (r == i && c == j) continue;
                    const Cell* nb = &cells[r * cols + c];
                    
                    if (nb->hasFlag) {
                        flags++;
                        continue;
                    }
                    if (nb->isRevealed) continue;
                    
                    int idx = indexMap[r][c];
                    if (idx == -1) {
                        if (unknownCount >= MAX_UNKNOWN_CELLS) continue;
                        idx = unknownCount++;
                        indexMap[r][c] = idx;
                        unknown[idx].row = r;
                        unknown[idx].col = c;
                        unknown[idx].index = idx;
                    }
                    neighborIdx[nbCount++] = idx;
                }
            }
            
            int required = cell->mineCount - flags;
            if (required < 0) required = 0;
            if (nbCount == 0 || required > nbCount) continue;
            
            if (*constrCount < MAX_CONSTRAINT_BUF) {
                Constraint* cstr = &constraints[*constrCount];
                cstr->neighborCount = nbCount;
                cstr->requiredMines = required;
                memcpy(cstr->neighborIndices, neighborIdx, nbCount * sizeof(int));
                (*constrCount)++;
            }
        }
    }
    
    return unknownCount;
}

static inline int popcount32(uint32_t x) {
    uint32_t r;
    __asm__("xorl %0, %0\n\tpopcntl %1, %0" : "=&r"(r) : "r"(x) : "cc");
    return (int)r;
}

void bruteForceRec(int idx, uint32_t mines, BruteState* s) {
    if (idx == s->n) {
        s->totalValid++;
        while (mines) {
            s->mineCounts[__builtin_ctz(mines)]++;
            mines &= mines - 1;
        }
        return;
    }

    unsigned allowed = 3;
    const int vc = s->varCount[idx];
    for (int k = 0; k < vc; k++) {
        int c = s->varCons[idx][k];
        int need = s->required[c] - popcount32(mines & s->mask[c]);
        unsigned rem = (unsigned)s->remAfter[idx][k];
        unsigned ok0 = (unsigned)need <= rem;
        unsigned ok1 = (unsigned)(need - 1) <= rem;
        allowed &= ok0 | (ok1 << 1);
        if (!allowed) return;
    }

    if (allowed & 1u) bruteForceRec(idx + 1, mines, s);
    if (allowed & 2u) bruteForceRec(idx + 1, mines | (1u << idx), s);
}

void splitIntoComponents(int unknownCount, const Constraint constraints[], int constrCount,
                         int componentId[], int* numComponents) {
    if (unknownCount == 0) {
        *numComponents = 0;
        return;
    }
    
    for (int i = 0; i < unknownCount; i++) componentId[i] = i;
    *numComponents = unknownCount;
    
    for (int c = 0; c < constrCount; c++) {
        int first = -1;
        for (int k = 0; k < constraints[c].neighborCount; k++) {
            int idx = constraints[c].neighborIndices[k];
            if (idx >= 0 && idx < unknownCount) {
                if (first == -1) {
                    first = idx;
                } else {
                    int oldId = componentId[idx];
                    int newId = componentId[first];
                    if (oldId != newId) {
                        for (int i = 0; i < unknownCount; i++) {
                            if (componentId[i] == oldId) componentId[i] = newId;
                        }
                        (*numComponents)--;
                    }
                }
            }
        }
    }
    
    int newId = 0;
    int mapping[MAX_UNKNOWN_CELLS];
    for (int i = 0; i < unknownCount; i++) mapping[i] = -1;
    
    for (int i = 0; i < unknownCount; i++) {
        if (mapping[componentId[i]] == -1) {
            mapping[componentId[i]] = newId++;
        }
        componentId[i] = mapping[componentId[i]];
    }
    *numComponents = newId;
}

ComponentResult analyzeComponent(const UnknownCellInfo unknown[], int unknownCount,
                                 const Constraint constraints[], int constrCount,
                                 const int localToGlobal[]) {
    ComponentResult res = {false, -1, -1, 1.1, false};

    if (unknownCount > MAX_COMPONENT_SIZE || unknownCount == 0) return res;
    if (constrCount > MAX_COMP_CONSTRAINTS) return res;

    BruteState s;
    memset(&s, 0, sizeof(s));
    s.n = unknownCount;

    for (int c = 0; c < constrCount; c++) {
        s.required[c] = constraints[c].requiredMines;
        
        uint32_t mask = 0;
        for (int k = 0; k < constraints[c].neighborCount; k++) {
            int v = constraints[c].neighborIndices[k];
            if (v < 0 || v >= unknownCount || ((mask >> v) & 1u)) return res;
            mask |= 1u << v;
        }
        s.mask[c] = mask;
        
        int rem = constraints[c].neighborCount - 1;
        while (mask) {
            int v = __builtin_ctz(mask);
            mask &= mask - 1;
            if (s.varCount[v] >= 8) return res;
            s.varCons[v][s.varCount[v]] = c;
            s.remAfter[v][s.varCount[v]] = rem--;
            s.varCount[v]++;
        }
    }
    
    bruteForceRec(0, 0u, &s);

    if (s.totalValid == 0) return res;

    double minProb = 1.1;
    int bestLocalIdx = -1;

    for (int i = 0; i < unknownCount; i++) {
        double prob = (double)s.mineCounts[i] / s.totalValid;
        int globalIdx = localToGlobal[i];

        if (prob == 0.0 || prob == 1.0) {
            res.foundGuaranteed = true;
            res.bestRow = unknown[globalIdx].row;
            res.bestCol = unknown[globalIdx].col;
            res.minProb = prob;
            res.isFlag = (prob == 1.0);
            return res;
        }

        if (prob < minProb) {
            minProb = prob;
            bestLocalIdx = i;
        }
    }

    if (bestLocalIdx != -1) {
        int globalIdx = localToGlobal[bestLocalIdx];
        res.bestRow = unknown[globalIdx].row;
        res.bestCol = unknown[globalIdx].col;
        res.minProb = minProb;
        res.isFlag = false;
    }

    return res;
}

bool solveByBruteForce(GameBoard* board) {
    if (!board || !board->cells) return false;
    
    int totalUnknown = 0;
    int totalCells = board->rows * board->cols;
    for (int i = 0; i < totalCells; i++) {
        if (!board->cells[i].isRevealed && !board->cells[i].hasFlag) {
            if (++totalUnknown > MAX_BRUTE_TOTAL_UNKNOWN) return false;
        }
    }
    
    UnknownCellInfo unknown[MAX_UNKNOWN_CELLS];
    Constraint constraints[MAX_CONSTRAINT_BUF];
    Constraint compConstraints[MAX_CONSTRAINT_BUF];
    int indexMap[MAX_ROWS][MAX_COLS];
    int constrCount = 0;
    int unknownCount = collectUnknownAndConstraints(board, unknown, constraints, &constrCount, indexMap);
    
    if (unknownCount <= 0 || unknownCount > MAX_BRUTE_UNKNOWN) return false;
    
    int componentId[MAX_BRUTE_UNKNOWN];
    int numComponents = 0;
    splitIntoComponents(unknownCount, constraints, constrCount, componentId, &numComponents);
    
    double globalMinProb = 1.1;
    int globalBestRow = -1, globalBestCol = -1;
    bool foundAnyMove = false;
    
    for (int comp = 0; comp < numComponents; comp++) {
        int compUnknownCount = 0;
        int compIndices[MAX_BRUTE_UNKNOWN];
        int globalToLocal[MAX_BRUTE_UNKNOWN];
        
        for (int i = 0; i < unknownCount; i++) {
            if (componentId[i] == comp) {
                globalToLocal[i] = compUnknownCount;
                compIndices[compUnknownCount++] = i;
            } else {
                globalToLocal[i] = -1;
            }
        }
        
        if (compUnknownCount == 0 || compUnknownCount > MAX_COMPONENT_SIZE) continue;
        
        int compConstrCount = 0;
        for (int c = 0; c < constrCount; c++) {
            if (componentId[constraints[c].neighborIndices[0]] != comp) continue;
            
            compConstraints[compConstrCount].neighborCount = constraints[c].neighborCount;
            compConstraints[compConstrCount].requiredMines = constraints[c].requiredMines;
            for (int k = 0; k < constraints[c].neighborCount; k++) {
                compConstraints[compConstrCount].neighborIndices[k] = globalToLocal[constraints[c].neighborIndices[k]];
            }
            compConstrCount++;
        }
        
        ComponentResult res = analyzeComponent(unknown, compUnknownCount, compConstraints, compConstrCount, compIndices);
        
        if (res.foundGuaranteed && res.bestRow >= 0 && res.bestRow < board->rows && 
            res.bestCol >= 0 && res.bestCol < board->cols) {
            if (res.isFlag) {
                Cell* cell = getCell(board, res.bestRow, res.bestCol);
                if (cell && !cell->hasFlag) {
                    setCellFlag(board, res.bestRow, res.bestCol, true);
                }
            } else {
                revealCell(board, res.bestRow, res.bestCol);
            }
            return true;
        }
        
        if (res.bestRow != -1 && res.minProb < globalMinProb) {
            globalMinProb = res.minProb;
            globalBestRow = res.bestRow;
            globalBestCol = res.bestCol;
            foundAnyMove = true;
        }
    }
    
    if (foundAnyMove && globalBestRow >= 0 && globalBestRow < board->rows && 
        globalBestCol >= 0 && globalBestCol < board->cols) {
        revealCell(board, globalBestRow, globalBestCol);
        return true;
    }
    
    return false;
}

#define MAX_MOVES (MAX_ROWS * MAX_COLS)

static int collectForcedMoves(const GameBoard* board, Move moves[]) {
    const int rows = board->rows;
    const int cols = board->cols;
    const Cell* cells = board->cells;
    int moveCount = 0;
    
    for (int i = 0; i < rows; i++) {
        const int rMin = i > 0 ? i - 1 : 0;
        const int rMax = i < rows - 1 ? i + 1 : rows - 1;
        
        for (int j = 0; j < cols; j++) {
            const Cell* cell = &cells[i * cols + j];
            if (!cell->isRevealed || cell->mineCount == 0) continue;
            
            const int cMin = j > 0 ? j - 1 : 0;
            const int cMax = j < cols - 1 ? j + 1 : cols - 1;
            
            int flags = 0;
            int unexposed = 0;
            Position nb[8];
            
            for (int r = rMin; r <= rMax; r++) {
                for (int c = cMin; c <= cMax; c++) {
                    if (r == i && c == j) continue;
                    const Cell* n = &cells[r * cols + c];
                    if (n->hasFlag) {
                        flags++;
                    } else if (!n->isRevealed) {
                        nb[unexposed].row = r;
                        nb[unexposed].col = c;
                        unexposed++;
                    }
                }
            }
            
            if (unexposed == 0) continue;
            
            bool allSafe = (cell->mineCount == flags);
            bool allMines = !allSafe && (cell->mineCount - flags == unexposed);
            if (!allSafe && !allMines) continue;
            
            if (moveCount + unexposed > MAX_MOVES) return moveCount;
            for (int k = 0; k < unexposed; k++) {
                moves[moveCount].row = nb[k].row;
                moves[moveCount].col = nb[k].col;
                moves[moveCount].isFlag = allMines;
                moveCount++;
            }
        }
    }
    return moveCount;
}

static bool fallbackMove(GameBoard* board) {
    bool canRisk = canMakeUnsafeRandomMove(board);
    
    Position closedCells[MAX_ROWS * MAX_COLS];
    int closedCount = 0;
    
    for (int i = 0; i < board->rows; i++) {
        for (int j = 0; j < board->cols; j++) {
            const Cell* c = getCell(board, i, j);
            if (!c->isRevealed && !c->hasFlag) {
                closedCells[closedCount].row = i;
                closedCells[closedCount].col = j;
                closedCount++;
            }
        }
    }
    
    if (closedCount == 0) return false;
    
    if (!canRisk) {
        Position safeCells[MAX_ROWS * MAX_COLS];
        int safeCount = 0;
        
        for (int i = 0; i < closedCount; i++) {
            Cell* c = getCell(board, closedCells[i].row, closedCells[i].col);
            if (c && !c->isMine) {
                safeCells[safeCount++] = closedCells[i];
            }
        }
        
        if (safeCount > 0) {
            int target = rand() % safeCount;
            revealCell(board, safeCells[target].row, safeCells[target].col);
            return true;
        }
    } else {
        int target = rand() % closedCount;
        revealCell(board, closedCells[target].row, closedCells[target].col);
        return true;
    }
    
    return false;
}

static bool botMove(GameBoard* board, bool useBruteForce) {
    if (!board || !board->cells) return false;
    
    if (board->firstMove) {
        int row = rand() % board->rows;
        int col = rand() % board->cols;
        placeMines(board, row, col);
        board->firstMove = false;
        revealCell(board, row, col);
        return true;
    }
    
    if (checkVictory(board)) return true;
    
    Move possibleMoves[MAX_MOVES];
    int moveCount = collectForcedMoves(board, possibleMoves);
    
    if (moveCount > 0) {
        return executeRandomMove(board, possibleMoves, moveCount);
    }
    
    if (useBruteForce && solveByBruteForce(board)) return true;
    
    return fallbackMove(board);
}

bool botMakeMoveSimple(GameBoard* board) {
    return botMove(board, false);
}

bool botMakeMoveHard(GameBoard* board) {
    return botMove(board, true);
}
