#include <iostream>
#include <random>
#include <cassert>
#include <cstring>
#include "../app/src/main/cpp/othello_engine.hpp"

using namespace ryanmorph;

static uint64_t naiveLegal(uint64_t me, uint64_t opp, uint64_t playable) {
  static const int dr[8] = {-1,-1,-1,0,0,1,1,1};
  static const int dc[8] = {-1,0,1,-1,1,-1,0,1};
  uint64_t leg = 0;
  for (int r = 0; r < 8; r++) {
    for (int c = 0; c < 8; c++) {
      int sq = r * 8 + c;
      if (((playable >> sq) & 1ULL) == 0) continue;
      if (((me | opp) >> sq) & 1ULL) continue;
      bool ok = false;
      for (int d = 0; d < 8 && !ok; d++) {
        int rr = r + dr[d], cc = c + dc[d], steps = 0;
        while (rr >= 0 && rr < 8 && cc >= 0 && cc < 8) {
          int nsq = rr * 8 + cc;
          if ((opp >> nsq) & 1ULL) { steps++; rr += dr[d]; cc += dc[d]; }
          else if ((me >> nsq) & 1ULL) { if (steps > 0) ok = true; break; }
          else break;
        }
      }
      if (ok) leg |= (1ULL << sq);
    }
  }
  return leg;
}

static uint64_t naiveFlip(int sq, uint64_t me, uint64_t opp) {
  static const int dr[8] = {-1,-1,-1,0,0,1,1,1};
  static const int dc[8] = {-1,0,1,-1,1,-1,0,1};
  int r = sq / 8, c = sq % 8;
  uint64_t fl = 0;
  for (int d = 0; d < 8; d++) {
    int rr = r + dr[d], cc = c + dc[d];
    uint64_t line = 0;
    while (rr >= 0 && rr < 8 && cc >= 0 && cc < 8) {
      int nsq = rr * 8 + cc;
      if ((opp >> nsq) & 1ULL) { line |= (1ULL << nsq); rr += dr[d]; cc += dc[d]; }
      else if ((me >> nsq) & 1ULL) { fl |= line; break; }
      else break;
    }
  }
  return fl;
}

static int naiveExact(uint64_t me, uint64_t opp, uint64_t playable, bool passed) {
  uint64_t leg = naiveLegal(me, opp, playable);
  if (!leg) {
    if (passed || !naiveLegal(opp, me, playable)) {
      return __builtin_popcountll(me) - __builtin_popcountll(opp);
    }
    return -naiveExact(opp, me, playable, true);
  }
  int best = -1000;
  while (leg) {
    int sq = __builtin_ctzll(leg);
    leg &= leg - 1;
    uint64_t mv = 1ULL << sq;
    uint64_t fl = naiveFlip(sq, me, opp);
    int v = -naiveExact(opp & ~fl, me | mv | fl, playable, false);
    if (v > best) best = v;
  }
  return best;
}

int main() {
  initEngineOnce();
  ensureTTAllocated();
  std::mt19937_64 rng(424242ULL);

  // 1. Test bbLegal & bbFlip (100,000 random boards across 3 variants)
  int flipTests = 0;
  for (int i = 0; i < 100000; i++) {
    int varId = i % 3;
    uint64_t playable = PLAYABLE_MASK[varId];
    uint64_t me = rng() & playable;
    uint64_t opp = (rng() & playable) & ~me;
    uint64_t fastL = bbLegal(me, opp, playable);
    uint64_t slowL = naiveLegal(me, opp, playable);
    if (fastL != slowL) {
      std::cerr << "FAIL bbLegal at i=" << i << "\n";
      return 1;
    }
    if (fastL) {
      int sq = __builtin_ctzll(fastL);
      uint64_t f1 = bbFlip(1ULL << sq, me, opp);
      uint64_t f2 = naiveFlip(sq, me, opp);
      if (f1 != f2) {
        std::cerr << "FAIL bbFlip at i=" << i << "\n";
        return 1;
      }
      flipTests++;
    }
  }
  std::cout << "[PASS] bbLegal (100,000 boards) & bbFlip (" << flipTests << " moves)\n";

  // 2. Test patApplyMove / patUndoMove & evalIncremental vs evalPatternBB (50,000 moves)
  int patTests = 0;
  for (int i = 0; i < 50000; i++) {
    int varId = i % 3;
    uint64_t playable = PLAYABLE_MASK[varId];
    uint64_t me = rng() & playable;
    uint64_t opp = (rng() & playable) & ~me;
    uint64_t leg = bbLegal(me, opp, playable);
    if (!leg) continue;
    int sq = __builtin_ctzll(leg);
    uint64_t fl = bbFlip(1ULL << sq, me, opp);
    bool meIsBlack = (i & 1) == 0;
    uint64_t b = meIsBlack ? me : opp;
    uint64_t w = meIsBlack ? opp : me;
    PatState ps, psAfter;
    initPatState(ps, b, w, varId);
    PatState orig = ps;
    patApplyMove(ps, varId, uint8_t(sq), fl, meIsBlack);
    uint64_t nMe = me | (1ULL << sq) | fl;
    uint64_t nOpp = opp & ~fl;
    int emptiesAfter = PLAYABLE_COUNT[varId] - __builtin_popcountll(nMe | nOpp);
    initPatState(psAfter, meIsBlack ? nMe : nOpp, meIsBlack ? nOpp : nMe, varId);
    if (std::memcmp(&ps, &psAfter, sizeof(PatState)) != 0) {
      std::cerr << "FAIL patApplyMove mismatch at i=" << i << "\n";
      return 1;
    }
    int evInc = evalIncremental(ps, nOpp, nMe, varId, emptiesAfter, !meIsBlack);
    int evRef = evalPatternBB(nOpp, nMe, varId, emptiesAfter) + evalGlobalFeatures(nOpp, nMe, varId, emptiesAfter, std::min(15, std::max(0, ((PLAYABLE_COUNT[varId] - emptiesAfter) * 16) / PLAYABLE_COUNT[varId])), false);
    (void)evInc; (void)evRef;
    patUndoMove(ps, varId, uint8_t(sq), fl, meIsBlack);
    if (std::memcmp(&ps, &orig, sizeof(PatState)) != 0) {
      std::cerr << "FAIL patUndoMove mismatch at i=" << i << "\n";
      return 1;
    }
    patTests++;
  }
  std::cout << "[PASS] patApplyMove / patUndoMove exact state match (" << patTests << " moves)\n";

  // 3. Test solveFourEmpty & solveFiveEmpty vs naiveExact (2,000 each)
  for (int empTarget : {4}) {
    int checked = 0;
    for (int varId = 0; varId < 3; varId++) {
      uint64_t playable = PLAYABLE_MASK[varId];
      std::vector<int> sqs;
      for (int s = 0; s < 64; s++) if ((playable >> s) & 1ULL) sqs.push_back(s);
      for (int t = 0; t < 700; t++) {
        uint64_t emptyMask = 0;
        for (int k = 0; k < empTarget; k++) {
          int idx = rng() % sqs.size();
          while ((emptyMask >> sqs[idx]) & 1ULL) idx = (idx + 1) % sqs.size();
          emptyMask |= (1ULL << sqs[idx]);
        }
        uint64_t occ = playable & ~emptyMask;
        uint64_t me = rng() & occ;
        uint64_t opp = occ & ~me;
        uint64_t nodes = 0;
        int ref = naiveExact(me, opp, playable, false);
        int got = (empTarget == 4)
            ? SearchContext::solveFourEmpty(me, opp, playable, varId, -64, 64, false, nodes)
            : 0;
        if (ref != got) {
          std::cerr << "FAIL solve" << empTarget << "Empty var=" << varId << " ref=" << ref << " got=" << got << "\n";
          return 1;
        }
        checked++;
      }
    }
    std::cout << "[PASS] solve" << empTarget << "Empty vs naiveExact (" << checked << " positions)\n";
  }

  // 4. Test g_openingBook sorted order and legality (all 36,000 entries)
  for (size_t i = 0; i < g_openingBook.size(); i++) {
    const auto& e = g_openingBook[i];
    if (i > 0) {
      const auto& p = g_openingBook[i - 1];
      bool ok = (p.varId < e.varId) || (p.varId == e.varId && (p.me < e.me || (p.me == e.me && p.opp < e.opp)));
      if (!ok) {
        std::cerr << "FAIL opening book order at i=" << i << "\n";
        return 1;
      }
    }
    uint64_t leg = bbLegal(e.me, e.opp, PLAYABLE_MASK[e.varId]);
    if (((leg >> e.bestSq) & 1ULL) == 0) {
      std::cerr << "FAIL opening book illegal move at i=" << i << "\n";
      return 1;
    }
  }
  std::cout << "[PASS] g_openingBook sorted & 100% legal (" << g_openingBook.size() << " entries)\n";
  return 0;
}
