#include <iostream>
#include <vector>
#include <random>
#include <iomanip>
#include <cmath>
#include <string>
#include <cstdint>
#include "../app/src/main/cpp/othello_engine.hpp"

using namespace ryanmorph;

struct OpeningPos { uint64_t black, white; int turn; };

static std::vector<OpeningPos> makeOpenings(int varId, int count, uint64_t seed, bool useBook) {
  std::vector<OpeningPos> res;
  std::mt19937_64 rng(seed + varId * 1009ULL);
  uint64_t playable = PLAYABLE_MASK[varId];
  uint64_t initB = (1ULL << 28) | (1ULL << 35);
  uint64_t initW = (1ULL << 27) | (1ULL << 36);
  for (int k = 0; k < count; k++) {
    if (useBook && k == 0) {
      res.push_back({initB, initW, 1});
      continue;
    }
    uint64_t b = initB, w = initW;
    int turn = 1;
    int plies = useBook ? (1 + (k % 3)) : (4 + (k % 5));
    for (int p = 0; p < plies; p++) {
      uint64_t me = (turn == 1) ? b : w, opp = (turn == 1) ? w : b;
      uint64_t leg = bbLegal(me, opp, playable);
      if (!leg) { turn = -turn; continue; }
      std::vector<int> mvs;
      while (leg) { mvs.push_back(__builtin_ctzll(leg)); leg &= leg - 1; }
      int sq = mvs[rng() % mvs.size()];
      uint64_t mv = 1ULL << sq, fl = bbFlip(mv, me, opp);
      if (turn == 1) { b = me | mv | fl; w = opp & ~fl; }
      else { w = me | mv | fl; b = opp & ~fl; }
      turn = -turn;
    }
    res.push_back({b, w, turn});
  }
  return res;
}

int main(int argc, char** argv) {
  initEngineOnce();
  ensureTTAllocated();

  int modeA = 4, modeB = 3;
  int msA = 60, msB = 60;
  int threads = 2;
  int gamesPerVar = 10; // *2 colors *3 variants = 60 games default
  bool useBook = true;
  uint64_t seed = 20261206ULL;

  for (int i = 1; i + 1 < argc; i += 2) {
    std::string k = argv[i];
    int v = std::stoi(argv[i + 1]);
    if (k == "--mode-a") modeA = v;
    else if (k == "--mode-b") modeB = v;
    else if (k == "--ms-a") msA = v;
    else if (k == "--ms-b") msB = v;
    else if (k == "--threads") threads = v;
    else if (k == "--pairs") gamesPerVar = v;
    else if (k == "--book") useBook = (v != 0);
    else if (k == "--seed") seed = uint64_t(v);
  }

  int wA = 0, d = 0, lA = 0;
  int vw[3] = {0}, vd[3] = {0}, vl[3] = {0};
  double diffSum = 0;
  uint64_t nA = 0, tMsA = 0, dpA = 0, mcA = 0, bkA = 0;
  uint64_t nB = 0, tMsB = 0, dpB = 0, mcB = 0, bkB = 0;

  for (int varId = 0; varId < 3; varId++) {
    auto ops = makeOpenings(varId, gamesPerVar, seed, useBook);
    uint64_t playable = PLAYABLE_MASK[varId];
    for (int oi = 0; oi < int(ops.size()); oi++) {
      for (int swap = 0; swap < 2; swap++) {
        clearLocklessTT();
        uint64_t b = ops[oi].black, w = ops[oi].white;
        int turn = ops[oi].turn;
        bool aIsBlack = (swap == 0);
        int passes = 0;
        while (passes < 2) {
          uint64_t me = (turn == 1) ? b : w, opp = (turn == 1) ? w : b;
          uint64_t leg = bbLegal(me, opp, playable);
          if (!leg) { passes++; turn = -turn; continue; }
          passes = 0;
          bool aTurn = (turn == 1) ? aIsBlack : !aIsBlack;
          int sq = -1;
          if (useBook && PLAYABLE_COUNT[varId] - __builtin_popcountll((b | w) & playable) >= PLAYABLE_COUNT[varId] - 12) {
            sq = lookupOpeningBook(me, opp, varId, leg);
          }
          if (sq >= 0) {
            if (aTurn) bkA++; else bkB++;
          } else {
            auto res = analyzeNative(b, w, turn, varId, aTurn ? modeA : modeB, aTurn ? msA : msB, 0, threads, "", false);
            sq = res.ranked.empty() ? __builtin_ctzll(leg) : res.ranked[0].sq;
            if (aTurn) { nA += res.nodes; tMsA += res.ms; dpA += res.depth; mcA++; }
            else { nB += res.nodes; tMsB += res.ms; dpB += res.depth; mcB++; }
          }
          uint64_t mv = 1ULL << sq, fl = bbFlip(mv, me, opp);
          if (turn == 1) { b = me | mv | fl; w = opp & ~fl; }
          else { w = me | mv | fl; b = opp & ~fl; }
          turn = -turn;
        }
        int bc = __builtin_popcountll(b), wc = __builtin_popcountll(w);
        int diffA = aIsBlack ? (bc - wc) : (wc - bc);
        diffSum += diffA;
        if (diffA > 0) { wA++; vw[varId]++; }
        else if (diffA < 0) { lA++; vl[varId]++; }
        else { d++; vd[varId]++; }
      }
    }
  }

  int tot = wA + d + lA;
  double p = (wA + 0.5 * d) / tot;
  double pc = std::max(0.01, std::min(0.99, p));
  double elo = -400.0 * std::log10(1.0 / pc - 1.0);
  double se = std::sqrt(pc * (1.0 - pc) / tot);
  double ci = 400.0 / std::log(10.0) * 1.96 * se / (pc * (1.0 - pc));

  std::cout << "[V10 d" << modeA << "(" << msA << "ms) vs d" << modeB << "(" << msB << "ms) | "
            << threads << "T | book=" << (useBook ? "ON" : "OFF") << " | " << tot << "g] "
            << "W-D-L: " << wA << "-" << d << "-" << lA
            << " (" << std::fixed << std::setprecision(1) << (p * 100.0) << "%, Elo "
            << std::showpos << std::setprecision(0) << elo << " +/-" << std::noshowpos << ci << "), "
            << "AvgDiff " << std::showpos << std::setprecision(2) << (diffSum / tot) << std::noshowpos
            << " | Var(0/1/2): " << vw[0] << "-" << vd[0] << "-" << vl[0]
            << " / " << vw[1] << "-" << vd[1] << "-" << vl[1]
            << " / " << vw[2] << "-" << vd[2] << "-" << vl[2]
            << " | BookHits " << bkA << "/" << bkB
            << " | NPS " << (tMsA ? nA * 1000ULL / tMsA : 0)
            << "\n";
  return 0;
}
