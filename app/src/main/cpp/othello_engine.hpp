#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <mutex>
#include <sstream>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include "pat_weights_data.hpp"
#include "pat_weights_v8.hpp"
#include "v10_eval_weights.hpp"
#include "opening_book_v11.hpp"

namespace ryanmorph {

static constexpr int EVAL_WIN = 10000;
static constexpr int TERM_BASE = 100000;
static constexpr int TERM_DISC_SCALE = 1000;
static constexpr int MAX_PLY = 64;

static constexpr uint64_t NOT_A = 0xfefefefefefefefeULL;
static constexpr uint64_t NOT_H = 0x7f7f7f7f7f7f7f7fULL;

static uint64_t PLAYABLE_MASK[3] = {0, 0, 0};
static int PLAYABLE_COUNT[3] = {60, 48, 60};
static int32_t STATIC_W[3][64];
static uint64_t QUAD_MASK[3][4];
static uint8_t SQ_QUAD[64];

static inline bool isPlayableRC(int varId, int r, int c) {
  if (varId == 0) { // octagon
    bool tl = (r == 0 && c <= 1) || (r == 1 && c == 0);
    bool tr = (r == 0 && c >= 6) || (r == 1 && c == 7);
    bool bl = (r == 7 && c <= 1) || (r == 6 && c == 0);
    bool br = (r == 7 && c >= 6) || (r == 6 && c == 7);
    return !(tl || tr || bl || br);
  } else if (varId == 1) { // cross
    return !((r <= 1 || r >= 6) && (c <= 1 || c >= 6));
  } else { // hollow
    return !((r == 1 || r == 6) && (c == 1 || c == 6));
  }
}

// 64-bit Kogge-Stone / Dumb7Fill legal moves
static inline uint64_t bbLegal(uint64_t me, uint64_t opp, uint64_t playable) {
  uint64_t empty = ~(me | opp) & playable;
  uint64_t oA = opp & NOT_A;
  uint64_t oH = opp & NOT_H;
  uint64_t leg = 0;

  uint64_t t = (me << 1) & oA;
  t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA;
  leg |= (t << 1) & NOT_A;

  t = (me >> 1) & oH;
  t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH;
  leg |= (t >> 1) & NOT_H;

  t = (me << 8) & opp;
  t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp;
  leg |= (t << 8);

  t = (me >> 8) & opp;
  t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp;
  leg |= (t >> 8);

  t = (me << 9) & oA;
  t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA;
  leg |= (t << 9) & NOT_A;

  t = (me >> 9) & oH;
  t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH;
  leg |= (t >> 9) & NOT_H;

  t = (me << 7) & oH;
  t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH;
  leg |= (t << 7) & NOT_H;

  t = (me >> 7) & oA;
  t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA;
  leg |= (t >> 7) & NOT_A;

  return leg & empty;
}

static inline uint64_t bbFlip(uint64_t mv, uint64_t me, uint64_t opp) {
  uint64_t oA = opp & NOT_A;
  uint64_t oH = opp & NOT_H;
  uint64_t f = 0;

  uint64_t t = (mv << 1) & oA;
  t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA; t |= (t << 1) & oA;
  f |= t & -uint64_t((((t << 1) & NOT_A) & me) != 0);

  t = (mv >> 1) & oH;
  t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH; t |= (t >> 1) & oH;
  f |= t & -uint64_t((((t >> 1) & NOT_H) & me) != 0);

  t = (mv << 8) & opp;
  t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp; t |= (t << 8) & opp;
  f |= t & -uint64_t(((t << 8) & me) != 0);

  t = (mv >> 8) & opp;
  t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp; t |= (t >> 8) & opp;
  f |= t & -uint64_t(((t >> 8) & me) != 0);

  t = (mv << 9) & oA;
  t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA; t |= (t << 9) & oA;
  f |= t & -uint64_t((((t << 9) & NOT_A) & me) != 0);

  t = (mv >> 9) & oH;
  t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH; t |= (t >> 9) & oH;
  f |= t & -uint64_t((((t >> 9) & NOT_H) & me) != 0);

  t = (mv << 7) & oH;
  t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH; t |= (t << 7) & oH;
  f |= t & -uint64_t((((t << 7) & NOT_H) & me) != 0);

  t = (mv >> 7) & oA;
  t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA; t |= (t >> 7) & oA;
  f |= t & -uint64_t((((t >> 7) & NOT_A) & me) != 0);

  return f;
}

// V6 Variant-Safe Exact Full-Line Stability Counter
static inline int countStableDiscs(uint64_t bb, uint64_t playable) {
  if (bb == 0) return 0;
  uint64_t wall = ~playable;
  constexpr uint64_t ROW0 = 0x00000000000000ffULL;
  constexpr uint64_t ROW7 = 0xff00000000000000ULL;

  uint64_t hL = bb & ((~NOT_A) | ((wall & NOT_H) << 1));
  hL |= bb & ((hL & NOT_H) << 1); hL |= bb & ((hL & NOT_H) << 1); hL |= bb & ((hL & NOT_H) << 1);
  hL |= bb & ((hL & NOT_H) << 1); hL |= bb & ((hL & NOT_H) << 1); hL |= bb & ((hL & NOT_H) << 1);
  uint64_t hR = bb & ((~NOT_H) | ((wall & NOT_A) >> 1));
  hR |= bb & ((hR & NOT_A) >> 1); hR |= bb & ((hR & NOT_A) >> 1); hR |= bb & ((hR & NOT_A) >> 1);
  hR |= bb & ((hR & NOT_A) >> 1); hR |= bb & ((hR & NOT_A) >> 1); hR |= bb & ((hR & NOT_A) >> 1);

  uint64_t vU = bb & (ROW0 | (wall << 8));
  vU |= bb & (vU << 8); vU |= bb & (vU << 8); vU |= bb & (vU << 8);
  vU |= bb & (vU << 8); vU |= bb & (vU << 8); vU |= bb & (vU << 8);
  uint64_t vD = bb & (ROW7 | (wall >> 8));
  vD |= bb & (vD >> 8); vD |= bb & (vD >> 8); vD |= bb & (vD >> 8);
  vD |= bb & (vD >> 8); vD |= bb & (vD >> 8); vD |= bb & (vD >> 8);

  uint64_t d1NW = bb & ((ROW0 | ~NOT_A) | ((wall & NOT_H) << 9));
  d1NW |= bb & ((d1NW & NOT_H) << 9); d1NW |= bb & ((d1NW & NOT_H) << 9); d1NW |= bb & ((d1NW & NOT_H) << 9);
  d1NW |= bb & ((d1NW & NOT_H) << 9); d1NW |= bb & ((d1NW & NOT_H) << 9); d1NW |= bb & ((d1NW & NOT_H) << 9);
  uint64_t d1SE = bb & ((ROW7 | ~NOT_H) | ((wall & NOT_A) >> 9));
  d1SE |= bb & ((d1SE & NOT_A) >> 9); d1SE |= bb & ((d1SE & NOT_A) >> 9); d1SE |= bb & ((d1SE & NOT_A) >> 9);
  d1SE |= bb & ((d1SE & NOT_A) >> 9); d1SE |= bb & ((d1SE & NOT_A) >> 9); d1SE |= bb & ((d1SE & NOT_A) >> 9);

  uint64_t d2NE = bb & ((ROW0 | ~NOT_H) | ((wall & NOT_A) << 7));
  d2NE |= bb & ((d2NE & NOT_A) << 7); d2NE |= bb & ((d2NE & NOT_A) << 7); d2NE |= bb & ((d2NE & NOT_A) << 7);
  d2NE |= bb & ((d2NE & NOT_A) << 7); d2NE |= bb & ((d2NE & NOT_A) << 7); d2NE |= bb & ((d2NE & NOT_A) << 7);
  uint64_t d2SW = bb & ((ROW7 | ~NOT_A) | ((wall & NOT_H) >> 7));
  d2SW |= bb & ((d2SW & NOT_H) >> 7); d2SW |= bb & ((d2SW & NOT_H) >> 7); d2SW |= bb & ((d2SW & NOT_H) >> 7);
  d2SW |= bb & ((d2SW & NOT_H) >> 7); d2SW |= bb & ((d2SW & NOT_H) >> 7); d2SW |= bb & ((d2SW & NOT_H) >> 7);

  uint64_t stable = (hL | hR) & (vU | vD) & (d1NW | d1SE) & (d2NE | d2SW);
  return __builtin_popcountll(stable);
}

// ===== PATTERN RUNTIME & V5 INCREMENTAL EVALUATION =====
struct SqPatEntry {
  uint8_t instIdx;
  int32_t pow3;
};

struct PatRuntime {
  int instCount = 0;
  uint8_t instL[34];
  uint8_t instSq[34][10];
  int32_t instRawOff[34];
  std::vector<int16_t> rawPhases[16];
  uint8_t sqPatCount[64];
  SqPatEntry sqPat[64][16];
};

static PatRuntime PAT_RT[3];
static std::once_flag g_initOnce;

static inline void symTransform(int s, int r, int c, int& dr, int& dc) {
  switch (s) {
    case 0: dr = r; dc = c; break;
    case 1: dr = r; dc = 7 - c; break;
    case 2: dr = 7 - r; dc = c; break;
    case 3: dr = 7 - r; dc = 7 - c; break;
    case 4: dr = c; dc = r; break;
    case 5: dr = c; dc = 7 - r; break;
    case 6: dr = 7 - c; dc = r; break;
    default: dr = 7 - c; dc = 7 - r; break;
  }
}

static void decodeSparseBlob(const uint8_t* blob, int blobLen, std::vector<int16_t>& out, int totalLen) {
  out.assign(totalLen, 0);
  int p = 0, outIdx = 0;
  auto readVarint = [&]() -> uint32_t {
    uint32_t res = 0;
    int sh = 0;
    while (p < blobLen) {
      uint8_t b = blob[p++];
      res |= uint32_t(b & 0x7f) << sh;
      if ((b & 0x80) == 0) break;
      sh += 7;
    }
    return res;
  };
  while (p < blobLen && outIdx < totalLen) {
    uint32_t v = readVarint();
    if (v == 0) {
      uint32_t run = readVarint();
      outIdx += int(run);
    } else {
      int32_t q = (v & 1) ? -int32_t((v + 1) >> 1) : int32_t(v >> 1);
      out[outIdx++] = int16_t(q * 2);
    }
  }
}

static std::vector<BookEntry> g_openingBook;

static void decodeOpeningBook() {
  static int8_t b64Lut[256];
  static bool lutInit = false;
  if (!lutInit) {
    std::memset(b64Lut, -1, sizeof(b64Lut));
    for (int i = 0; i < 26; i++) { b64Lut['A' + i] = i; b64Lut['a' + i] = 26 + i; }
    for (int i = 0; i < 10; i++) b64Lut['0' + i] = 52 + i;
    b64Lut[uint8_t('+')] = 62; b64Lut[uint8_t('/')] = 63;
    lutInit = true;
  }
  const size_t rawBytes = size_t(OPENING_BOOK_COUNT) * 18;
  std::vector<uint8_t> raw;
  raw.reserve(rawBytes);
  uint32_t val = 0;
  int valb = -8;
  for (const char* p = OPENING_BOOK_B64; *p; ++p) {
    int8_t d = b64Lut[uint8_t(*p)];
    if (d == -1) {
      if (*p == '=') break;
      continue;
    }
    val = (val << 6) + d;
    valb += 6;
    if (valb >= 0) {
      raw.push_back(uint8_t((val >> valb) & 0xff));
      valb -= 8;
    }
  }
  g_openingBook.resize(OPENING_BOOK_COUNT);
  for (int i = 0; i < OPENING_BOOK_COUNT; i++) {
    const uint8_t* ptr = raw.data() + size_t(i) * 18;
    uint64_t me = 0, opp = 0;
    std::memcpy(&me, ptr, 8);
    std::memcpy(&opp, ptr + 8, 8);
    g_openingBook[i].me = me;
    g_openingBook[i].opp = opp;
    g_openingBook[i].varId = ptr[16];
    g_openingBook[i].bestSq = ptr[17];
  }
}

static void initEngineOnce() {
  std::call_once(g_initOnce, []() {
    decodeOpeningBook();
    for (int r = 0; r < 8; r++) {
      for (int c = 0; c < 8; c++) {
        SQ_QUAD[r * 8 + c] = uint8_t(((r >= 4) ? 2 : 0) | ((c >= 4) ? 1 : 0));
      }
    }
    for (int vi = 0; vi < 3; vi++) {
      uint64_t pm = 0;
      int cnt = 0;
      for (int q = 0; q < 4; q++) QUAD_MASK[vi][q] = 0;

      for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
          int sq = r * 8 + c;
          if (isPlayableRC(vi, r, c)) {
            pm |= (1ULL << sq);
            QUAD_MASK[vi][SQ_QUAD[sq]] |= (1ULL << sq);
            cnt++;
            int w = 0;
            bool isCorner = (r == 0 || r == 7) && (c == 0 || c == 7);
            bool isEdge = (r == 0 || r == 7 || c == 0 || c == 7);
            if (vi == 0) {
              bool anchor = ((r == 0 || r == 7) && (c == 2 || c == 5)) || ((c == 0 || c == 7) && (r == 2 || r == 5));
              bool bevel = (r == 1 || r == 6) && (c == 1 || c == 6);
              bool trap = ((r == 1 || r == 6) && (c == 2 || c == 5)) || ((c == 1 || c == 6) && (r == 2 || r == 5));
              w = anchor ? 280 : bevel ? 120 : trap ? -150 : isEdge ? 60 : 0;
            } else if (vi == 1) {
              bool anchor = ((r == 0 || r == 7) && (c == 2 || c == 5)) || ((c == 0 || c == 7) && (r == 2 || r == 5));
              bool inner = (r == 2 || r == 5) && (c == 2 || c == 5);
              bool trap = ((r == 1 || r == 6) && (c >= 2 && c <= 5)) || ((c == 1 || c == 6) && (r >= 2 && r <= 5));
              w = anchor ? 280 : inner ? 136 : trap ? -145 : isEdge ? 58 : 0;
            } else {
              bool inner = (r == 2 || r == 5) && (c == 2 || c == 5);
              bool trap = ((r == 0 || r == 7) && (c == 1 || c == 6)) || ((c == 0 || c == 7) && (r == 1 || r == 6)) ||
                          ((r == 1 || r == 6) && (c == 2 || c == 5)) || ((c == 1 || c == 6) && (r == 2 || r == 5));
              w = isCorner ? 286 : inner ? 152 : trap ? -152 : isEdge ? 62 : 0;
            }
            STATIC_W[vi][sq] = w;
          } else {
            STATIC_W[vi][sq] = -9999;
          }
        }
      }
      PLAYABLE_MASK[vi] = pm;
      PLAYABLE_COUNT[vi] = cnt;

      const PatSpec* specs = (vi == 0) ? PAT_SPECS_0 : (vi == 1) ? PAT_SPECS_1 : PAT_SPECS_2;
      const uint8_t* const* blobs = (vi == 0) ? PAT_V8_BLOBS_0 : (vi == 1) ? PAT_V8_BLOBS_1 : PAT_V8_BLOBS_2;
      const int* blobLens = (vi == 0) ? PAT_V8_BLOB_LENS_0 : (vi == 1) ? PAT_V8_BLOB_LENS_1 : PAT_V8_BLOB_LENS_2;

      PatRuntime& rt = PAT_RT[vi];
      int totalCanon = 0;
      int totalRaw = 0;
      rt.instCount = 0;
      std::memset(rt.sqPatCount, 0, sizeof(rt.sqPatCount));

      std::vector<int32_t> canonMaps[9];
      int famCanonOff[9];
      int famRawOff[9];
      int famTotal[9];

      for (int fam = 0; fam < 9; fam++) {
        int L = specs[fam].len;
        int total = 1;
        int pow3[10];
        for (int i = 0; i < L; i++) total *= 3;
        for (int i = 0; i < L; i++) {
          int p = 1;
          for (int j = i + 1; j < L; j++) p *= 3;
          pow3[i] = p;
        }
        canonMaps[fam].assign(total, -1);
        int trits[10];
        int numCanon = 0;
        for (int idx = 0; idx < total; idx++) {
          if (canonMaps[fam][idx] != -1) continue;
          int tmp = idx;
          for (int i = L - 1; i >= 0; i--) { trits[i] = tmp % 3; tmp /= 3; }
          int mIdx = 0;
          for (int i = 0; i < L; i++) mIdx += trits[specs[fam].mirror[i]] * pow3[i];
          int id = numCanon++;
          canonMaps[fam][idx] = id;
          canonMaps[fam][mIdx] = id;
        }

        famCanonOff[fam] = totalCanon;
        famRawOff[fam] = totalRaw;
        famTotal[fam] = total;

        uint64_t seenMasks[8];
        int seenCount = 0;
        for (int s = 0; s < 8; s++) {
          uint64_t mask = 0;
          uint8_t mapped[10];
          for (int k = 0; k < L; k++) {
            int sq0 = specs[fam].cells[k];
            int dr, dc;
            symTransform(s, sq0 / 8, sq0 % 8, dr, dc);
            uint8_t dsq = uint8_t(dr * 8 + dc);
            mapped[k] = dsq;
            mask |= (1ULL << dsq);
          }
          bool dup = false;
          for (int j = 0; j < seenCount; j++) if (seenMasks[j] == mask) { dup = true; break; }
          if (!dup) {
            seenMasks[seenCount++] = mask;
            int idxI = rt.instCount++;
            rt.instL[idxI] = uint8_t(L);
            rt.instRawOff[idxI] = totalRaw;
            for (int k = 0; k < L; k++) {
              uint8_t sq = mapped[k];
              rt.instSq[idxI][k] = sq;
              if (rt.sqPatCount[sq] < 16) {
                rt.sqPat[sq][rt.sqPatCount[sq]++] = {uint8_t(idxI), int32_t(pow3[k])};
              }
            }
          }
        }
        totalCanon += numCanon;
        totalRaw += total;
      }

      std::vector<int16_t> tmpPhase;
      for (int ph = 0; ph < 16; ph++) {
        decodeSparseBlob(blobs[ph], blobLens[ph], tmpPhase, totalCanon);
        rt.rawPhases[ph].resize(totalRaw);
        for (int fam = 0; fam < 9; fam++) {
          int cOff = famCanonOff[fam];
          int rOff = famRawOff[fam];
          int tot = famTotal[fam];
          const int32_t* cm = canonMaps[fam].data();
          int16_t* dst = rt.rawPhases[ph].data() + rOff;
          const int16_t* src = tmpPhase.data() + cOff;
          for (int idx = 0; idx < tot; idx++) {
            dst[idx] = src[cm[idx]];
          }
        }
      }
    }
  });
}

// V9 Lean Incremental Pattern State
struct PatState {
  int32_t idxB[34]; // Black=1, White=2
  int32_t idxW[34]; // White=1, Black=2
};

static inline void initPatState(PatState& ps, uint64_t blackBB, uint64_t whiteBB, int varId) {
  const PatRuntime& rt = PAT_RT[varId];
  for (int i = 0; i < rt.instCount; i++) {
    int L = rt.instL[i];
    const uint8_t* sqs = rt.instSq[i];
    int32_t ib = 0, iw = 0;
    for (int k = 0; k < L; k++) {
      uint8_t sq = sqs[k];
      int isB = int((blackBB >> sq) & 1ULL);
      int isW = int((whiteBB >> sq) & 1ULL);
      ib = ib * 3 + (isB + (isW << 1));
      iw = iw * 3 + (isW + (isB << 1));
    }
    ps.idxB[i] = ib;
    ps.idxW[i] = iw;
  }

}

static inline void patApplyMove(PatState& ps, int varId, uint8_t sq, uint64_t fl, bool meIsBlack) {
  const PatRuntime& rt = PAT_RT[varId];
  int cnt = rt.sqPatCount[sq];
  const SqPatEntry* ent = rt.sqPat[sq];
  if (meIsBlack) {
    for (int i = 0; i < cnt; i++) {
      int32_t p = ent[i].pow3;
      uint8_t ii = ent[i].instIdx;
      ps.idxB[ii] += p;
      ps.idxW[ii] += (p << 1);
    }
    uint64_t t = fl;
    while (t) {
      uint8_t fsq = uint8_t(__builtin_ctzll(t));
      t &= t - 1;
      int fc = rt.sqPatCount[fsq];
      const SqPatEntry* fe = rt.sqPat[fsq];
      for (int i = 0; i < fc; i++) {
        int32_t p = fe[i].pow3;
        uint8_t ii = fe[i].instIdx;
        ps.idxB[ii] -= p;
        ps.idxW[ii] += p;
      }
    }
  } else {
    for (int i = 0; i < cnt; i++) {
      int32_t p = ent[i].pow3;
      uint8_t ii = ent[i].instIdx;
      ps.idxB[ii] += (p << 1);
      ps.idxW[ii] += p;
    }
    uint64_t t = fl;
    while (t) {
      uint8_t fsq = uint8_t(__builtin_ctzll(t));
      t &= t - 1;
      int fc = rt.sqPatCount[fsq];
      const SqPatEntry* fe = rt.sqPat[fsq];
      for (int i = 0; i < fc; i++) {
        int32_t p = fe[i].pow3;
        uint8_t ii = fe[i].instIdx;
        ps.idxB[ii] += p;
        ps.idxW[ii] -= p;
      }
    }
  }
}

static inline void patUndoMove(PatState& ps, int varId, uint8_t sq, uint64_t fl, bool meIsBlack) {
  const PatRuntime& rt = PAT_RT[varId];
  int cnt = rt.sqPatCount[sq];
  const SqPatEntry* ent = rt.sqPat[sq];
  if (meIsBlack) {
    for (int i = 0; i < cnt; i++) {
      int32_t p = ent[i].pow3;
      uint8_t ii = ent[i].instIdx;
      ps.idxB[ii] -= p;
      ps.idxW[ii] -= (p << 1);
    }
    uint64_t t = fl;
    while (t) {
      uint8_t fsq = uint8_t(__builtin_ctzll(t));
      t &= t - 1;
      int fc = rt.sqPatCount[fsq];
      const SqPatEntry* fe = rt.sqPat[fsq];
      for (int i = 0; i < fc; i++) {
        int32_t p = fe[i].pow3;
        uint8_t ii = fe[i].instIdx;
        ps.idxB[ii] += p;
        ps.idxW[ii] -= p;
      }
    }
  } else {
    for (int i = 0; i < cnt; i++) {
      int32_t p = ent[i].pow3;
      uint8_t ii = ent[i].instIdx;
      ps.idxB[ii] -= (p << 1);
      ps.idxW[ii] -= p;
    }
    uint64_t t = fl;
    while (t) {
      uint8_t fsq = uint8_t(__builtin_ctzll(t));
      t &= t - 1;
      int fc = rt.sqPatCount[fsq];
      const SqPatEntry* fe = rt.sqPat[fsq];
      for (int i = 0; i < fc; i++) {
        int32_t p = fe[i].pow3;
        uint8_t ii = fe[i].instIdx;
        ps.idxB[ii] -= p;
        ps.idxW[ii] += p;
      }
    }
  }
}

static inline int evalGlobalFeatures(uint64_t me, uint64_t opp, int varId, int empties, int ph, bool includeMob) {
  static const int16_t* WF[3] = {V8_W_FRONT_0, V8_W_FRONT_1, V8_W_FRONT_2};
  static const int16_t* WM[3] = {V8_W_MOB_0, V8_W_MOB_1, V8_W_MOB_2};
  static const int16_t* WP[3] = {V8_W_PAR_0, V8_W_PAR_1, V8_W_PAR_2};
  uint64_t pm = PLAYABLE_MASK[varId];
  uint64_t emptyBB = ~(me | opp) & pm;
  uint64_t adj = ((emptyBB << 1) & NOT_A) | ((emptyBB >> 1) & NOT_H) | (emptyBB << 8) | (emptyBB >> 8)
               | ((emptyBB << 9) & NOT_A) | ((emptyBB >> 9) & NOT_H) | ((emptyBB << 7) & NOT_H) | ((emptyBB >> 7) & NOT_A);
  int fDiff = __builtin_popcountll(opp & adj) - __builtin_popcountll(me & adj);
  int par = (empties & 1) ? 1 : -1;
  int32_t g = int32_t(WF[varId][ph]) * fDiff + int32_t(WP[varId][ph]) * par;
  if (includeMob) {
    int mDiff = __builtin_popcountll(bbLegal(me, opp, pm)) - __builtin_popcountll(bbLegal(opp, me, pm));
    g += int32_t(WM[varId][ph]) * mDiff;
  }
  return g;
}

static inline int evalIncremental(const PatState& ps, uint64_t me, uint64_t opp, int varId, int empties, bool meIsBlack) {
  if (empties == 0) {
    int d = __builtin_popcountll(me) - __builtin_popcountll(opp);
    return d > 0 ? TERM_BASE + d * TERM_DISC_SCALE : d < 0 ? -TERM_BASE + d * TERM_DISC_SCALE : 0;
  }
  const PatRuntime& rt = PAT_RT[varId];
  int pc = PLAYABLE_COUNT[varId]; int ph = ((pc - empties) * 16) / pc; if (ph < 0) ph = 0; else if (ph > 15) ph = 15;
  const int16_t* w = rt.rawPhases[ph].data();
  const int32_t* arr = meIsBlack ? ps.idxB : ps.idxW;
  int32_t sum = 0;
  int n = rt.instCount;
  for (int i = 0; i < n; i++) {
    sum += w[rt.instRawOff[i] + arr[i]];
  }
  int32_t patScore = (sum * 3) >> 1;
  if (patScore > EVAL_WIN) patScore = EVAL_WIN;
  else if (patScore < -EVAL_WIN) patScore = -EVAL_WIN;

  const V10PhaseWeights& vw = V10_WEIGHTS[varId][ph];
  uint64_t pm = PLAYABLE_MASK[varId];
  uint64_t emptyBB = ~(me | opp) & pm;
  uint64_t adj = ((emptyBB << 1) & NOT_A) | ((emptyBB >> 1) & NOT_H) | (emptyBB << 8) | (emptyBB >> 8)
               | ((emptyBB << 9) & NOT_A) | ((emptyBB >> 9) & NOT_H) | ((emptyBB << 7) & NOT_H) | ((emptyBB >> 7) & NOT_A);
  int fDiff = __builtin_popcountll(opp & adj) - __builtin_popcountll(me & adj);
  uint64_t adjOpp = (((opp << 1) & NOT_A) | ((opp >> 1) & NOT_H) | (opp << 8) | (opp >> 8)
                  | ((opp << 9) & NOT_A) | ((opp >> 9) & NOT_H) | ((opp << 7) & NOT_H) | ((opp >> 7) & NOT_A)) & emptyBB;
  uint64_t adjMe  = (((me << 1) & NOT_A) | ((me >> 1) & NOT_H) | (me << 8) | (me >> 8)
                  | ((me << 9) & NOT_A) | ((me >> 9) & NOT_H) | ((me << 7) & NOT_H) | ((me >> 7) & NOT_A)) & emptyBB;
  int potMob = __builtin_popcountll(adjOpp) - __builtin_popcountll(adjMe);
  int mDiff = 0;
  int sDiff = 0;
  if (empties <= 36) {
    mDiff = __builtin_popcountll(bbLegal(me, opp, pm)) - __builtin_popcountll(bbLegal(opp, me, pm));
    sDiff = countStableDiscs(me, pm) - countStableDiscs(opp, pm);
  }
  int par = (empties & 1) ? 1 : -1;

  int32_t scaled = ((patScore * int32_t(vw.patScale256)) >> 8)
                 + int32_t(vw.wFront) * fDiff
                 + int32_t(vw.wMob) * mDiff
                 + int32_t(vw.wPotMob) * potMob
                 + int32_t(vw.wStab) * sDiff
                 + int32_t(vw.wPar) * par;
  return scaled > EVAL_WIN ? EVAL_WIN : scaled < -EVAL_WIN ? -EVAL_WIN : scaled;
}

static inline int evalPatternBB(uint64_t me, uint64_t opp, int varId, int empties) {
  if (empties == 0) {
    int d = __builtin_popcountll(me) - __builtin_popcountll(opp);
    return d > 0 ? TERM_BASE + d * TERM_DISC_SCALE : d < 0 ? -TERM_BASE + d * TERM_DISC_SCALE : 0;
  }
  const PatRuntime& rt = PAT_RT[varId];
  int pc = PLAYABLE_COUNT[varId]; int ph = ((pc - empties) * 16) / pc; if (ph < 0) ph = 0; else if (ph > 15) ph = 15;
  const int16_t* w = rt.rawPhases[ph].data();
  int32_t sum = 0;

  #define TRIT(sq) (int((me >> (sq)) & 1ULL) + (int((opp >> (sq)) & 1ULL) << 1))
  for (int i = 0; i < rt.instCount; i++) {
    const uint8_t* sqs = rt.instSq[i];
    int idx = 0;
    switch (rt.instL[i]) {
      case 10:
        idx = TRIT(sqs[0]);
        idx = idx * 3 + TRIT(sqs[1]); idx = idx * 3 + TRIT(sqs[2]); idx = idx * 3 + TRIT(sqs[3]);
        idx = idx * 3 + TRIT(sqs[4]); idx = idx * 3 + TRIT(sqs[5]); idx = idx * 3 + TRIT(sqs[6]);
        idx = idx * 3 + TRIT(sqs[7]); idx = idx * 3 + TRIT(sqs[8]); idx = idx * 3 + TRIT(sqs[9]);
        break;
      case 8:
        idx = TRIT(sqs[0]);
        idx = idx * 3 + TRIT(sqs[1]); idx = idx * 3 + TRIT(sqs[2]); idx = idx * 3 + TRIT(sqs[3]);
        idx = idx * 3 + TRIT(sqs[4]); idx = idx * 3 + TRIT(sqs[5]); idx = idx * 3 + TRIT(sqs[6]);
        idx = idx * 3 + TRIT(sqs[7]);
        break;
      case 6:
        idx = TRIT(sqs[0]);
        idx = idx * 3 + TRIT(sqs[1]); idx = idx * 3 + TRIT(sqs[2]); idx = idx * 3 + TRIT(sqs[3]);
        idx = idx * 3 + TRIT(sqs[4]); idx = idx * 3 + TRIT(sqs[5]);
        break;
      case 5:
        idx = TRIT(sqs[0]);
        idx = idx * 3 + TRIT(sqs[1]); idx = idx * 3 + TRIT(sqs[2]); idx = idx * 3 + TRIT(sqs[3]);
        idx = idx * 3 + TRIT(sqs[4]);
        break;
      default: {
        int L = rt.instL[i];
        for (int k = 0; k < L; k++) idx = idx * 3 + TRIT(sqs[k]);
        break;
      }
    }
    sum += w[rt.instRawOff[i] + idx];
  }
  #undef TRIT

  int32_t scaled = (sum * 3) >> 1;
  return scaled > EVAL_WIN ? EVAL_WIN : scaled < -EVAL_WIN ? -EVAL_WIN : scaled;
}

// ===== ARM64-SAFE LOCKLESS TRANSPOSITION TABLE (1M entries * 16 bytes = 16MB each -> 32MB total) =====
static constexpr uint32_t TT_SIZE = 1u << 20;
static constexpr uint32_t TT_MASK = TT_SIZE - 1;

struct LocklessTTEntry {
  std::atomic<uint64_t> keyXorData;
  std::atomic<uint64_t> data;
};

static std::atomic<uint8_t> g_ttGen{1};

static inline uint64_t packTTData(int32_t score, int8_t depth, uint8_t flag, uint8_t move, uint8_t gen) {
  uint8_t flGen = (flag & 0x03) | ((gen & 0x3f) << 2);
  return (uint64_t(uint32_t(score))) | (uint64_t(uint8_t(depth)) << 32) | (uint64_t(flGen) << 40) | (uint64_t(move) << 48);
}

static inline void unpackTTData(uint64_t d, int32_t& score, int8_t& depth, uint8_t& flag, uint8_t& move) {
  score = int32_t(uint32_t(d & 0xffffffffULL));
  depth = int8_t((d >> 32) & 0xff);
  flag = uint8_t((d >> 40) & 0x03);
  move = uint8_t((d >> 48) & 0xff);
}

static LocklessTTEntry* g_mainTT = nullptr;
static LocklessTTEntry* g_exactTT = nullptr;
static std::once_flag g_ttAllocOnce;

static void ensureTTAllocated() {
  std::call_once(g_ttAllocOnce, []() {
    g_mainTT = new LocklessTTEntry[TT_SIZE];
    g_exactTT = new LocklessTTEntry[TT_SIZE];
    for (uint32_t i = 0; i < TT_SIZE; i++) {
      g_mainTT[i].keyXorData.store(0, std::memory_order_relaxed);
      g_mainTT[i].data.store(0, std::memory_order_relaxed);
      g_exactTT[i].keyXorData.store(0, std::memory_order_relaxed);
      g_exactTT[i].data.store(0, std::memory_order_relaxed);
    }
  });
}

static inline void clearLocklessTT() {
  ensureTTAllocated();
  for (uint32_t i = 0; i < TT_SIZE; i++) {
    g_mainTT[i].data.store(0, std::memory_order_relaxed);
    g_exactTT[i].data.store(0, std::memory_order_relaxed);
  }
}

static inline uint64_t splitmix64(uint64_t x) {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

static inline uint64_t hashPosition(uint64_t me, uint64_t opp, int varId) {
  return splitmix64(me ^ splitmix64(opp + uint64_t(varId) * 0x517cc1b727220a95ULL));
}

static inline bool ttProbe(LocklessTTEntry* tt, uint64_t key, int32_t& score, int8_t& depth, uint8_t& flag, uint8_t& move) {
  uint32_t base = uint32_t(key) & (TT_MASK & ~3u);
  for (int slot = 0; slot < 4; slot++) {
    uint32_t idx = base | uint32_t(slot);
    uint64_t d = tt[idx].data.load(std::memory_order_acquire);
    if (d == 0) continue;
    uint64_t kxd = tt[idx].keyXorData.load(std::memory_order_relaxed);
    if ((kxd ^ d) == key) {
      unpackTTData(d, score, depth, flag, move);
      if (flag != 0) return true;
    }
  }
  return false;
}

static inline void ttStore(LocklessTTEntry* tt, uint64_t key, int32_t score, int8_t depth, uint8_t flag, uint8_t move) {
  uint32_t base = uint32_t(key) & (TT_MASK & ~3u);
  uint8_t curGen = g_ttGen.load(std::memory_order_relaxed) & 0x3f;
  uint32_t target = base;
  int bestEff = 1000000;

  for (int slot = 0; slot < 4; slot++) {
    uint32_t idx = base | uint32_t(slot);
    uint64_t d = tt[idx].data.load(std::memory_order_acquire);
    uint64_t k = tt[idx].keyXorData.load(std::memory_order_relaxed) ^ d;
    uint8_t fl = uint8_t((d >> 40) & 0x03);
    if (fl == 0) {
      target = idx;
      break;
    }
    int8_t dp = int8_t((d >> 32) & 0xff);
    uint8_t gen = uint8_t((d >> 42) & 0x3f);
    if (k == key) {
      if (gen == curGen && dp > depth + 1 && flag != 1) return;
      target = idx;
      break;
    }
    int eff = int(dp) - ((gen != curGen) ? 4 : 0);
    if (eff < bestEff) {
      bestEff = eff;
      target = idx;
    }
  }

  uint64_t newD = packTTData(score, depth, flag, move, curGen);
  tt[target].keyXorData.store(key ^ newD, std::memory_order_relaxed);
  tt[target].data.store(newD, std::memory_order_release);
}

// ===== SEARCH WORKER CONTEXT =====
struct ModeConfig {
  int code; // 3, 4, 5, 6
  int maxDepth;
  int exactThresh;
  int budgetMs;
  bool useIID;
  bool useSingular;
};

static inline ModeConfig getModeConfig(int modeInt) {
  switch (modeInt) {
    case 3: return {3, 60, 27, 3000, true, false};
    case 5: return {5, 63, 31, 15000, true, true};
    case 6: return {6, 64, 34, 28000, true, true};
    default: return {4, 62, 29, 6500, true, false};
  }
}

static std::atomic<bool> g_cancel{false};
static constexpr uint32_t BUSY_SIZE = 16384;
static std::atomic<uint64_t> g_busyHash[BUSY_SIZE];

struct SearchContext {
  int varId = 0;
  uint64_t playable = 0;
  int playableCount = 60;
  ModeConfig cfg;
  std::chrono::steady_clock::time_point t0;
  double budgetMs = 7500.0;
  std::atomic<bool>* localStop = nullptr;
  uint64_t nodes = 0;
  bool abort = false;

  uint8_t killer[MAX_PLY][2];
  int32_t history[64];
  uint8_t counterMove[65];

  SearchContext() {
    std::memset(killer, 64, sizeof(killer));
    std::memset(history, 0, sizeof(history));
    std::memset(counterMove, 64, sizeof(counterMove));
  }

  inline bool shouldAbort() {
    if ((++nodes & 255ULL) == 0) {
      if (g_cancel.load(std::memory_order_relaxed) || (localStop && localStop->load(std::memory_order_relaxed))) {
        abort = true;
        return true;
      }
      auto now = std::chrono::steady_clock::now();
      double elapsed = std::chrono::duration<double, std::milli>(now - t0).count();
      if (elapsed > budgetMs) {
        abort = true;
        return true;
      }
    }
    return abort;
  }

  inline void updateHistory(uint8_t sq, int d, bool bonusPositive) {
    int32_t bonus = std::min(1024, d * d * 2);
    if (bonusPositive) {
      history[sq] += bonus - ((history[sq] * bonus) >> 14);
    } else {
      history[sq] -= (bonus >> 1) + ((history[sq] * (bonus >> 1)) >> 14);
    }
  }

  static inline int solveOneEmpty(uint64_t me, uint64_t opp, uint64_t playable) {
    uint64_t e = ~(me | opp) & playable;
    uint64_t fl = bbFlip(e, me, opp);
    if (fl) return __builtin_popcountll(me | e | fl) - __builtin_popcountll(opp & ~fl);
    uint64_t flOpp = bbFlip(e, opp, me);
    if (flOpp) return __builtin_popcountll(me & ~flOpp) - __builtin_popcountll(opp | e | flOpp);
    return __builtin_popcountll(me) - __builtin_popcountll(opp);
  }

  static inline int solveTwoEmpty(uint64_t me, uint64_t opp, uint64_t playable, int beta, bool passed, uint64_t& nodesRef) {
    uint64_t e = ~(me | opp) & playable;
    uint64_t m1 = e & (~e + 1);
    uint64_t m2 = e ^ m1;

    int best = -1000;
    uint64_t fl1 = bbFlip(m1, me, opp);
    if (fl1) {
      ++nodesRef;
      int v1 = -solveOneEmpty(opp & ~fl1, me | m1 | fl1, playable);
      if (v1 >= beta) return v1;
      best = v1;
    }
    uint64_t fl2 = bbFlip(m2, me, opp);
    if (fl2) {
      ++nodesRef;
      int v2 = -solveOneEmpty(opp & ~fl2, me | m2 | fl2, playable);
      if (v2 > best) best = v2;
    }
    if (fl1 || fl2) return best;
    if (passed) return __builtin_popcountll(me) - __builtin_popcountll(opp);

    int oppBest = -1000;
    uint64_t ofl1 = bbFlip(m1, opp, me);
    if (ofl1) {
      ++nodesRef;
      oppBest = -solveOneEmpty(me & ~ofl1, opp | m1 | ofl1, playable);
    }
    uint64_t ofl2 = bbFlip(m2, opp, me);
    if (ofl2) {
      ++nodesRef;
      int ov2 = -solveOneEmpty(me & ~ofl2, opp | m2 | ofl2, playable);
      if (ov2 > oppBest) oppBest = ov2;
    }
    if (ofl1 || ofl2) return -oppBest;
    return __builtin_popcountll(me) - __builtin_popcountll(opp);
  }

  // V5 Fast 3-empty leaf solver without recursion
  static inline int solveThreeEmpty(uint64_t me, uint64_t opp, uint64_t playable, int alpha, int beta, bool passed, uint64_t& nodesRef) {
    uint64_t e = ~(me | opp) & playable;
    uint64_t m1 = e & (~e + 1);
    uint64_t e2 = e ^ m1;
    uint64_t m2 = e2 & (~e2 + 1);
    uint64_t m3 = e2 ^ m2;

    uint64_t ms[3] = {m1, m2, m3};
    int best = -1000;
    bool anyLegal = false;

    for (int i = 0; i < 3; i++) {
      uint64_t mv = ms[i];
      uint64_t fl = bbFlip(mv, me, opp);
      if (!fl) continue;
      anyLegal = true;
      ++nodesRef;
      int v = -solveTwoEmpty(opp & ~fl, me | mv | fl, playable, -alpha, false, nodesRef);
      if (v > best) best = v;
      if (v > alpha) alpha = v;
      if (alpha >= beta) return best;
    }
    if (anyLegal) return best;
    if (passed) return __builtin_popcountll(me) - __builtin_popcountll(opp);

    // me has no legal move -> opp plays
    int oppBest = -1000;
    bool oppAny = false;
    int oppAlpha = -beta;
    int oppBeta = -alpha;
    for (int i = 0; i < 3; i++) {
      uint64_t mv = ms[i];
      uint64_t ofl = bbFlip(mv, opp, me);
      if (!ofl) continue;
      oppAny = true;
      ++nodesRef;
      int v = -solveTwoEmpty(me & ~ofl, opp | mv | ofl, playable, -oppAlpha, false, nodesRef);
      if (v > oppBest) oppBest = v;
      if (v > oppAlpha) oppAlpha = v;
      if (oppAlpha >= oppBeta) return -oppBest;
    }
    if (oppAny) return -oppBest;
    return __builtin_popcountll(me) - __builtin_popcountll(opp);
  }

  // V8 Fast 4-empty leaf solver with parity-first ordering
  static inline int solveFourEmpty(uint64_t me, uint64_t opp, uint64_t playable, int varId, int alpha, int beta, bool passed, uint64_t& nodesRef) {
    uint64_t e = ~(me | opp) & playable;
    bool quadOdd[4] = {
      (__builtin_popcountll(e & QUAD_MASK[varId][0]) & 1) != 0,
      (__builtin_popcountll(e & QUAD_MASK[varId][1]) & 1) != 0,
      (__builtin_popcountll(e & QUAD_MASK[varId][2]) & 1) != 0,
      (__builtin_popcountll(e & QUAD_MASK[varId][3]) & 1) != 0
    };
    uint64_t ms[4];
    int sc[4];
    uint64_t rem = e;
    for (int i = 0; i < 4; i++) {
      uint64_t m = rem & (~rem + 1);
      rem ^= m;
      int sq = __builtin_ctzll(m);
      ms[i] = m;
      sc[i] = STATIC_W[varId][sq] + (quadOdd[SQ_QUAD[sq]] ? 260 : 0);
    }
    // Simple 4-element insertion sort
    for (int i = 1; i < 4; i++) {
      uint64_t m = ms[i]; int s = sc[i]; int j = i - 1;
      while (j >= 0 && sc[j] < s) { ms[j + 1] = ms[j]; sc[j + 1] = sc[j]; j--; }
      ms[j + 1] = m; sc[j + 1] = s;
    }
    int best = -1000;
    bool anyLegal = false;
    for (int i = 0; i < 4; i++) {
      uint64_t mv = ms[i];
      uint64_t fl = bbFlip(mv, me, opp);
      if (!fl) continue;
      anyLegal = true;
      ++nodesRef;
      int v = -solveThreeEmpty(opp & ~fl, me | mv | fl, playable, -beta, -alpha, false, nodesRef);
      if (v > best) best = v;
      if (v > alpha) alpha = v;
      if (alpha >= beta) return best;
    }
    if (anyLegal) return best;
    if (passed) return __builtin_popcountll(me) - __builtin_popcountll(opp);
    return -solveFourEmpty(opp, me, playable, varId, -beta, -alpha, true, nodesRef);
  }

  int solveExact(uint64_t me, uint64_t opp, int emp, int alpha, int beta, bool passed, int ply) {
    if (emp == 4) {
      ++nodes;
      return solveFourEmpty(me, opp, playable, varId, alpha, beta, passed, nodes);
    }
    if (emp == 3) {
      ++nodes;
      return solveThreeEmpty(me, opp, playable, alpha, beta, passed, nodes);
    }
    if (emp == 2) {
      ++nodes;
      return solveTwoEmpty(me, opp, playable, beta, passed, nodes);
    }
    if (emp == 1) {
      ++nodes;
      return solveOneEmpty(me, opp, playable);
    }
    if (emp == 0) return __builtin_popcountll(me) - __builtin_popcountll(opp);
    if (shouldAbort()) return 0;
    if (alpha >= playableCount) return alpha;
    if (beta <= -playableCount) return beta;

    if (emp >= 8 && alpha > -playableCount && beta < playableCount) {
      int oppStable = countStableDiscs(opp, playable);
      int maxScore = playableCount - 2 * oppStable;
      if (maxScore <= alpha) return maxScore;
      int meStable = countStableDiscs(me, playable);
      int minScore = 2 * meStable - playableCount;
      if (minScore >= beta) return minScore;
    }

    uint64_t key = 0;
    uint8_t ttm = 64;
    if (emp >= 5) {
      key = hashPosition(me, opp, varId);
      int32_t sc; int8_t dp; uint8_t fl;
      if (ttProbe(g_exactTT, key, sc, dp, fl, ttm)) {
        if (dp >= emp) {
          if (fl == 1) return sc;
          if (fl == 2) { if (sc > alpha) alpha = sc; }
          else if (sc < beta) beta = sc;
          if (alpha >= beta) return sc;
        }
      }
    }

    uint64_t leg = bbLegal(me, opp, playable);
    if (leg == 0) {
      if (passed) return __builtin_popcountll(me) - __builtin_popcountll(opp);
      int sub = -solveExact(opp, me, emp, -beta, -alpha, true, ply + 1);
      return abort ? 0 : sub;
    }

    int a0 = alpha;
    int best = -1000;
    uint8_t bm = 64;
    if (ttm < 64 && ((leg >> ttm) & 1ULL)) {
      uint64_t mv = 1ULL << ttm;
      uint64_t fl = bbFlip(mv, me, opp);
      int v = -solveExact(opp & ~fl, me | mv | fl, emp - 1, -beta, -alpha, false, ply + 1);
      if (abort) return 0;
      best = v;
      bm = ttm;
      if (v > alpha) alpha = v;
      if (alpha >= beta) {
        if (emp >= 5) ttStore(g_exactTT, key, best, int8_t(emp), 2, bm);
        return best;
      }
      leg ^= mv;
      if (!leg) {
        if (emp >= 5) {
          uint8_t flag = (best <= a0) ? 3 : 1;
          ttStore(g_exactTT, key, best, int8_t(emp), flag, bm);
        }
        return best;
      }
    }

    uint8_t moves[36];
    int32_t scores[36];
    uint64_t childMe[36];
    uint64_t childOpp[36];
    bool hasCached = false;
    int n = 0;
    uint64_t tmp = leg;
    while (tmp) {
      uint8_t sq = uint8_t(__builtin_ctzll(tmp));
      tmp &= tmp - 1;
      moves[n++] = sq;
    }

    int safePly = std::min(ply, MAX_PLY - 1);
    if (n > 1 && emp >= 5) {
      hasCached = true;
      bool doExactETC = (emp >= 7);
      uint64_t emptyBB = ~(me | opp) & playable;
      bool quadOdd[4] = {
        (__builtin_popcountll(emptyBB & QUAD_MASK[varId][0]) & 1) != 0,
        (__builtin_popcountll(emptyBB & QUAD_MASK[varId][1]) & 1) != 0,
        (__builtin_popcountll(emptyBB & QUAD_MASK[varId][2]) & 1) != 0,
        (__builtin_popcountll(emptyBB & QUAD_MASK[varId][3]) & 1) != 0
      };
      int parityBonus = (emp <= 10) ? 260 : 180;
      for (int i = 0; i < n; i++) {
        uint8_t sq = moves[i];
        uint64_t mv = 1ULL << sq;
        uint64_t fl = bbFlip(mv, me, opp);
        uint64_t nMe = me | mv | fl;
        uint64_t nOpp = opp & ~fl;
        childMe[i] = nMe;
        childOpp[i] = nOpp;
        if (doExactETC) {
          uint64_t cKey = hashPosition(nOpp, nMe, varId);
          int32_t cSc = 0; int8_t cDp = -1; uint8_t cFl = 0; uint8_t cMv = 64;
          if (ttProbe(g_exactTT, cKey, cSc, cDp, cFl, cMv)) {
            if (cDp >= emp - 1 && (cFl == 1 || cFl == 3) && -cSc >= beta) {
              ttStore(g_exactTT, key, beta, int8_t(emp), 2, sq);
              return beta;
            }
          }
        }
        if (sq == ttm) {
          scores[i] = 1000000000;
        } else {
          int oppMob = __builtin_popcountll(bbLegal(nOpp, nMe, playable));
          int32_t sc = STATIC_W[varId][sq] - oppMob * 520 + (history[sq] >> 3);
          if (sq == killer[safePly][0]) sc += 320;
          else if (sq == killer[safePly][1]) sc += 180;
          if (oppMob == 0) sc += 4200;
          if (quadOdd[SQ_QUAD[sq]]) sc += parityBonus;
          scores[i] = sc;
        }
      }
      for (int i = 1; i < n; i++) {
        uint8_t sq = moves[i];
        int32_t sc = scores[i];
        uint64_t cm = childMe[i];
        uint64_t co = childOpp[i];
        int j = i - 1;
        while (j >= 0 && scores[j] < sc) {
          moves[j + 1] = moves[j];
          scores[j + 1] = scores[j];
          childMe[j + 1] = childMe[j];
          childOpp[j + 1] = childOpp[j];
          j--;
        }
        moves[j + 1] = sq;
        scores[j + 1] = sc;
        childMe[j + 1] = cm;
        childOpp[j + 1] = co;
      }
    }

    if (bm >= 64) bm = moves[0];
    for (int i = 0; i < n; i++) {
      uint8_t sq = moves[i];
      uint64_t nMe, nOpp;
      if (hasCached) {
        nMe = childMe[i];
        nOpp = childOpp[i];
      } else {
        uint64_t mv = 1ULL << sq;
        uint64_t fl = bbFlip(mv, me, opp);
        nMe = me | mv | fl;
        nOpp = opp & ~fl;
      }

      int v;
      if (i == 0 && best == -1000) {
        v = -solveExact(nOpp, nMe, emp - 1, -beta, -alpha, false, ply + 1);
      } else {
        v = -solveExact(nOpp, nMe, emp - 1, -alpha - 1, -alpha, false, ply + 1);
        if (!abort && v > alpha && v < beta) {
          v = -solveExact(nOpp, nMe, emp - 1, -beta, -v, false, ply + 1);
        }
      }
      if (abort) return 0;
      if (v > best) { best = v; bm = sq; }
      if (v > alpha) alpha = v;
      if (alpha >= beta) {
        if (sq != killer[safePly][0]) {
          killer[safePly][1] = killer[safePly][0];
          killer[safePly][0] = sq;
        }
        break;
      }
    }

    if (emp >= 5 && !abort) {
      uint8_t flag = (best <= a0) ? 3 : (best >= beta ? 2 : 1);
      ttStore(g_exactTT, key, best, int8_t(emp), flag, bm);
    }
    return best;
  }

  int searchMid(uint64_t me, uint64_t opp, int emp, int depth, int alpha, int beta, bool passed, int ply, uint8_t prevSq, bool meIsBlack, PatState& ps) {
    if (shouldAbort()) return 0;
    int safePly = std::min(ply, MAX_PLY - 1);
    int effDepth = std::min(depth, MAX_PLY - safePly);
    if (effDepth <= 0) return evalIncremental(ps, me, opp, varId, emp, meIsBlack);

    uint64_t key = hashPosition(me, opp, varId);
    uint8_t ttm = 64;
    int32_t ttScore = 0;
    int8_t ttDepth = -1;
    uint8_t ttFlag = 0;
    if (ttProbe(g_mainTT, key, ttScore, ttDepth, ttFlag, ttm)) {
      if (ttDepth >= effDepth) {
        if (ttFlag == 1) return ttScore;
        if (ttFlag == 2) { if (ttScore > alpha) alpha = ttScore; }
        else if (ttScore < beta) beta = ttScore;
        if (alpha >= beta) return ttScore;
      }
    }

    uint64_t leg = bbLegal(me, opp, playable);
    if (leg == 0) {
      if (passed || bbLegal(opp, me, playable) == 0) {
        int d = __builtin_popcountll(me) - __builtin_popcountll(opp);
        return d > 0 ? TERM_BASE + d * TERM_DISC_SCALE : d < 0 ? -TERM_BASE + d * TERM_DISC_SCALE : 0;
      }
      int sub = -searchMid(opp, me, emp, effDepth, -beta, -alpha, true, safePly + 1, 64, !meIsBlack, ps);
      return abort ? 0 : sub;
    }

    bool isPv = (beta - alpha) > 1;

    int staticEval = 0;
    bool hasStatic = false;

    // Calibrated Upper & Controlled Lower Multi-ProbCut (V10 depth>=4)
    if (!passed && !isPv && effDepth >= 4 && emp > 22 && std::abs(alpha) < TERM_BASE && std::abs(beta) < TERM_BASE) {
      int sig = (varId == 0) ? 260 : (varId == 1 ? 300 : 310);
      double tMultHi = (effDepth == 4) ? 1.65 : ((cfg.code >= 6) ? 2.05 : (cfg.code == 5 ? 1.90 : 1.80));
      int baseMHi = int(std::round(sig * tMultHi));
      int pcDepth = effDepth >= 7 ? effDepth - 4 : (effDepth >= 6 ? effDepth - 3 : effDepth - 2);

      int pcBeta = std::min(EVAL_WIN, beta + baseMHi);
      int pcValHi = searchMid(me, opp, emp, pcDepth, pcBeta - 1, pcBeta, false, safePly + 1, prevSq, meIsBlack, ps);
      if (abort) return 0;
      if (pcValHi >= pcBeta) return beta;

      if (effDepth >= 6 && emp > 24) {
        double tMultLo = (cfg.code >= 6) ? 2.40 : 2.30;
        int baseMLo = int(std::round(sig * tMultLo));
        int pcAlpha = std::max(-EVAL_WIN, alpha - baseMLo);
        int pcValLo = searchMid(me, opp, emp, pcDepth, pcAlpha, pcAlpha + 1, false, safePly + 1, prevSq, meIsBlack, ps);
        if (abort) return 0;
        if (pcValLo <= pcAlpha) return alpha;
      }
    }

    uint8_t moves[36];
    int32_t scores[36];
    uint64_t childMe[36];
    uint64_t childOpp[36];
    uint64_t childFlips[36];
    bool hasChildren = false;
    int n = 0;
    uint64_t tmp = leg;
    while (tmp) {
      uint8_t sq = uint8_t(__builtin_ctzll(tmp));
      tmp &= tmp - 1;
      moves[n++] = sq;
    }

    // IID at PV nodes without TT move; IIR at non-PV nodes
    if (cfg.useIID && isPv && ttm >= 64 && effDepth >= 5 && safePly < 24 && n > 1) {
      searchMid(me, opp, emp, effDepth - 3, alpha, beta, passed, safePly, prevSq, meIsBlack, ps);
      if (abort) return 0;
      ttProbe(g_mainTT, key, ttScore, ttDepth, ttFlag, ttm);
    } else if (!isPv && ttm >= 64 && effDepth >= 4 && n > 2) {
      effDepth--;
    }

    bool canFutility = !passed && !isPv && effDepth <= 3 && emp > 24 && std::abs(alpha) < TERM_BASE && std::abs(beta) < TERM_BASE;
    static const int FUT_MARGIN[4] = {0, 180, 340, 520};
    if (canFutility && !hasStatic) {
      staticEval = evalIncremental(ps, me, opp, varId, emp, meIsBlack);
      hasStatic = true;
    }

    int futMargin = canFutility ? FUT_MARGIN[effDepth] : 0;
    uint8_t ck = counterMove[prevSq <= 64 ? prevSq : 64];

    bool needOppMob = (effDepth >= 3 && n > 2);
    bool doETC = (!isPv && effDepth >= 4 && n > 1);
    if (needOppMob || doETC) {
      hasChildren = true;
      for (int i = 0; i < n; i++) {
        uint8_t sq = moves[i];
        uint64_t mv = 1ULL << sq;
        uint64_t fl = bbFlip(mv, me, opp);
        uint64_t nMe = me | mv | fl;
        uint64_t nOpp = opp & ~fl;
        childMe[i] = nMe;
        childOpp[i] = nOpp;
        childFlips[i] = fl;

        if (doETC) {
          uint64_t cKey = hashPosition(nOpp, nMe, varId);
          int32_t cScore = 0; int8_t cDepth = -1; uint8_t cFlag = 0; uint8_t cMove = 64;
          if (ttProbe(g_mainTT, cKey, cScore, cDepth, cFlag, cMove)) {
            if (cDepth >= effDepth - 1 && (cFlag == 1 || cFlag == 3) && -cScore >= beta) {
              ttStore(g_mainTT, key, beta, int8_t(effDepth), 2, sq);
              return beta;
            }
          }
        }

        if (sq == ttm) {
          scores[i] = 1000000000;
        } else {
          int32_t sc = STATIC_W[varId][sq] + (history[sq] >> 2);
          if (sq == ck) sc += 360;
          if (sq == killer[safePly][0]) sc += 310;
          else if (sq == killer[safePly][1]) sc += 205;
          if (needOppMob) {
            int oppMob = __builtin_popcountll(bbLegal(nOpp, nMe, playable));
            sc -= oppMob * 26;
            if (oppMob == 0) sc += 600;
          }
          scores[i] = sc;
        }
      }
      for (int i = 1; i < n; i++) {
        uint8_t sq = moves[i];
        int32_t sc = scores[i];
        uint64_t cm = childMe[i];
        uint64_t co = childOpp[i];
        uint64_t cf = childFlips[i];
        int j = i - 1;
        while (j >= 0 && scores[j] < sc) {
          moves[j + 1] = moves[j];
          scores[j + 1] = scores[j];
          childMe[j + 1] = childMe[j];
          childOpp[j + 1] = childOpp[j];
          childFlips[j + 1] = childFlips[j];
          j--;
        }
        moves[j + 1] = sq;
        scores[j + 1] = sc;
        childMe[j + 1] = cm;
        childOpp[j + 1] = co;
        childFlips[j + 1] = cf;
      }
    } else {
      for (int i = 0; i < n; i++) {
        uint8_t sq = moves[i];
        if (sq == ttm) {
          scores[i] = 1000000000;
        } else {
          int32_t sc = STATIC_W[varId][sq] + (history[sq] >> 2);
          if (sq == ck) sc += 360;
          if (sq == killer[safePly][0]) sc += 310;
          else if (sq == killer[safePly][1]) sc += 205;
          scores[i] = sc;
        }
      }
      for (int i = 1; i < n; i++) {
        uint8_t sq = moves[i];
        int32_t sc = scores[i];
        int j = i - 1;
        while (j >= 0 && scores[j] < sc) {
          moves[j + 1] = moves[j];
          scores[j + 1] = scores[j];
          j--;
        }
        moves[j + 1] = sq;
        scores[j + 1] = sc;
      }
    }

    // Singular extension for D5/D6
    int singularExt = 0;
    if (cfg.useSingular && isPv && effDepth >= 7 && safePly <= 8 && n > 1 && ttm < 64 && ttFlag != 3 && ttDepth >= effDepth - 2 && std::abs(ttScore) < TERM_BASE) {
      int sBeta = ttScore - 220;
      int sDepth = (effDepth - 1) >> 1;
      bool otherAbove = false;
      int maxAlts = std::min(n, 5);
      for (int j = 0; j < maxAlts; j++) {
        uint8_t alt = moves[j];
        if (alt == ttm) continue;
        uint64_t nMe, nOpp, fl;
        if (hasChildren) {
          nMe = childMe[j]; nOpp = childOpp[j]; fl = childFlips[j];
        } else {
          uint64_t mv = 1ULL << alt;
          fl = bbFlip(mv, me, opp);
          nMe = me | mv | fl; nOpp = opp & ~fl;
        }
        patApplyMove(ps, varId, alt, fl, meIsBlack);
        int sv = -searchMid(nOpp, nMe, emp - 1, sDepth, -sBeta, -sBeta + 1, false, safePly + 1, alt, !meIsBlack, ps);
        patUndoMove(ps, varId, alt, fl, meIsBlack);
        if (abort) return 0;
        if (sv >= sBeta) { otherAbove = true; break; }
      }
      if (!otherAbove) singularExt = 1;
    }

    int a0 = alpha;
    int best = -1000000000;
    uint8_t bm = moves[0];
    int searched = 0;
    bool nearEndgame = (emp <= 25);
    uint8_t searchedMoves[36];
    int searchedMoveCount = 0;

    for (int i = 0; i < n; i++) {
      uint8_t sq = moves[i];
      bool isTactical = (STATIC_W[varId][sq] >= 80) || sq == ttm || sq == killer[safePly][0] || sq == killer[safePly][1] || sq == ck;
      if (searched > 0 && canFutility && !isTactical && staticEval + futMargin + std::max(0, STATIC_W[varId][sq] >> 1) <= alpha) {
        continue;
      }

      uint64_t nMe, nOpp, fl;
      if (hasChildren) {
        nMe = childMe[i]; nOpp = childOpp[i]; fl = childFlips[i];
      } else {
        uint64_t mv = 1ULL << sq;
        fl = bbFlip(mv, me, opp);
        nMe = me | mv | fl; nOpp = opp & ~fl;
      }
      int ext = (searched == 0 && sq == ttm) ? singularExt : 0;
      int nextD = std::min(MAX_PLY - safePly - 1, effDepth - 1 + ext);

      patApplyMove(ps, varId, sq, fl, meIsBlack);
      int v;
      if (searched == 0) {
        v = -searchMid(nOpp, nMe, emp - 1, nextD, -beta, -alpha, false, safePly + 1, sq, !meIsBlack, ps);
      } else {
        int rd = 0;
        if (!nearEndgame && searched >= 5 && effDepth >= 4 && !isTactical && !isPv) {
          rd = (searched >= 7 && effDepth >= 5 && history[sq] < 160) ? 2 : 1;
        }
        v = -searchMid(nOpp, nMe, emp - 1, effDepth - 1 - rd, -alpha - 1, -alpha, false, safePly + 1, sq, !meIsBlack, ps);
        if (!abort && rd && v > alpha) {
          v = -searchMid(nOpp, nMe, emp - 1, effDepth - 1, -alpha - 1, -alpha, false, safePly + 1, sq, !meIsBlack, ps);
        }
        if (!abort && v > alpha && v < beta) {
          v = -searchMid(nOpp, nMe, emp - 1, effDepth - 1, -beta, -v, false, safePly + 1, sq, !meIsBlack, ps);
        }
      }
      patUndoMove(ps, varId, sq, fl, meIsBlack);

      if (abort) return 0;
      searchedMoves[searchedMoveCount++] = sq;
      searched++;
      if (v > best) { best = v; bm = sq; }
      if (v > alpha) alpha = v;
      if (alpha >= beta) {
        if (sq != killer[safePly][0]) {
          killer[safePly][1] = killer[safePly][0];
          killer[safePly][0] = sq;
        }
        updateHistory(sq, effDepth, true);
        for (int k = 0; k < searchedMoveCount - 1; k++) {
          updateHistory(searchedMoves[k], effDepth, false);
        }
        if (prevSq <= 64) counterMove[prevSq] = sq;
        break;
      }
    }

    if (searched == 0) {
      if (passed || bbLegal(opp, me, playable) == 0) {
        int d = __builtin_popcountll(me) - __builtin_popcountll(opp);
        return d > 0 ? TERM_BASE + d * TERM_DISC_SCALE : d < 0 ? -TERM_BASE + d * TERM_DISC_SCALE : 0;
      }
      return -searchMid(opp, me, emp, effDepth, -beta, -alpha, true, safePly + 1, 64, !meIsBlack, ps);
    }

    uint8_t flag = (best <= a0) ? 3 : (best >= beta ? 2 : 1);
    ttStore(g_mainTT, key, best, int8_t(effDepth), flag, bm);
    return best;
  }
};

struct RankedMoveResult {
  int sq;
  int raw;
  bool isBest;
  std::vector<int> pv;
};

struct SearchResult {
  bool exact = false;
  int depth = 0;
  int threads = 1;
  uint64_t nodes = 0;
  int ms = 1;
  uint64_t nps = 0;
  std::vector<RankedMoveResult> ranked;
};

static std::vector<int> extractPV(uint64_t me, uint64_t opp, int varId, uint8_t firstSq, bool exact) {
  std::vector<int> pv;
  pv.push_back(firstSq);
  uint64_t mv = 1ULL << firstSq;
  uint64_t fl = bbFlip(mv, me, opp);
  uint64_t curMe = opp & ~fl;
  uint64_t curOpp = me | mv | fl;
  uint64_t playable = PLAYABLE_MASK[varId];
  int passes = 0;

  for (int step = 0; step < 32; step++) {
    uint64_t leg = bbLegal(curMe, curOpp, playable);
    if (leg == 0) {
      passes++;
      if (passes >= 2) break;
      std::swap(curMe, curOpp);
      continue;
    }
    passes = 0;
    uint64_t key = hashPosition(curMe, curOpp, varId);
    int32_t sc; int8_t dp; uint8_t flg; uint8_t ttm = 64;
    bool hit = exact ? ttProbe(g_exactTT, key, sc, dp, flg, ttm) : ttProbe(g_mainTT, key, sc, dp, flg, ttm);
    if (!hit || ttm >= 64 || ((leg >> ttm) & 1ULL) == 0) break;
    pv.push_back(ttm);
    uint64_t m2 = 1ULL << ttm;
    uint64_t f2 = bbFlip(m2, curMe, curOpp);
    uint64_t nxtMe = curOpp & ~f2;
    uint64_t nxtOpp = curMe | m2 | f2;
    curMe = nxtMe;
    curOpp = nxtOpp;
  }
  return pv;
}

static thread_local int32_t g_tlHistory[3][64] = {{0}};

static inline int lookupOpeningBook(uint64_t me, uint64_t opp, int varId, uint64_t leg) {
  static const int invSym[8] = {0, 1, 2, 3, 4, 6, 5, 7};
  uint64_t cMe = me, cOpp = opp;
  int bestS = 0;
  for (int s = 1; s < 8; s++) {
    uint64_t tm = 0, to = 0;
    uint64_t t = me;
    while (t) { int sq = __builtin_ctzll(t); t &= t - 1; int dr, dc; symTransform(s, sq / 8, sq % 8, dr, dc); tm |= (1ULL << (dr * 8 + dc)); }
    t = opp;
    while (t) { int sq = __builtin_ctzll(t); t &= t - 1; int dr, dc; symTransform(s, sq / 8, sq % 8, dr, dc); to |= (1ULL << (dr * 8 + dc)); }
    if (tm < cMe || (tm == cMe && to < cOpp)) { cMe = tm; cOpp = to; bestS = s; }
  }
  int lo = 0, hi = OPENING_BOOK_COUNT - 1;
  while (lo <= hi) {
    int mid = lo + ((hi - lo) >> 1);
    const BookEntry& be = g_openingBook[mid];
    if (be.varId < varId || (be.varId == varId && (be.me < cMe || (be.me == cMe && be.opp < cOpp)))) {
      lo = mid + 1;
    } else if (be.varId > varId || (be.varId == varId && (be.me > cMe || (be.me == cMe && be.opp > cOpp)))) {
      hi = mid - 1;
    } else {
      int csq = be.bestSq;
      int dr, dc;
      symTransform(invSym[bestS], csq / 8, csq % 8, dr, dc);
      int sq = dr * 8 + dc;
      if ((leg >> sq) & 1ULL) return sq;
      break;
    }
  }
  return -1;
}

static SearchResult analyzeNative(
    uint64_t blackBB,
    uint64_t whiteBB,
    int turnInt,
    int varId,
    int modeInt,
    int budgetOverrideMs = 0,
    int maxDepthOverride = 0,
    int threadsOverride = 0,
    const std::string& histJson = "",
    bool useBook = true
) {
  (void)histJson;
  initEngineOnce();
  ensureTTAllocated();
  g_cancel.store(false, std::memory_order_relaxed);
  g_ttGen.fetch_add(1, std::memory_order_relaxed);

  varId = (varId == 1 || varId == 2) ? varId : 0;
  uint64_t playable = PLAYABLE_MASK[varId];
  bool meIsBlack = (turnInt >= 0);
  uint64_t bClean = blackBB & playable;
  uint64_t wClean = whiteBB & playable;
  uint64_t me = meIsBlack ? bClean : wClean;
  uint64_t opp = meIsBlack ? wClean : bClean;
  int empties = PLAYABLE_COUNT[varId] - __builtin_popcountll(me | opp);

  ModeConfig cfg = getModeConfig(modeInt);
  if (budgetOverrideMs > 0) cfg.budgetMs = budgetOverrideMs;
  if (maxDepthOverride > 0) cfg.maxDepth = maxDepthOverride;

  uint64_t leg = bbLegal(me, opp, playable);
  SearchResult out;
  if (leg == 0) return out;

  if (useBook && empties >= PLAYABLE_COUNT[varId] - 18 && budgetOverrideMs == 0) {
    int bsq = lookupOpeningBook(me, opp, varId, leg);
    if (bsq >= 0) {
      out.exact = false;
      out.depth = 8;
      out.threads = 1;
      out.nodes = 1;
      out.ms = 1;
      out.nps = 1000;
      uint64_t t = leg;
      while (t) {
        int sq = __builtin_ctzll(t);
        t &= t - 1;
        RankedMoveResult rm;
        rm.sq = sq;
        rm.isBest = (sq == bsq);
        rm.raw = rm.isBest ? 100 : (STATIC_W[varId][sq] - 50);
        rm.pv.push_back(sq);
        out.ranked.push_back(std::move(rm));
      }
      std::sort(out.ranked.begin(), out.ranked.end(), [](const RankedMoveResult& a, const RankedMoveResult& b) {
        if (a.isBest != b.isBest) return a.isBest;
        return a.raw > b.raw;
      });
      return out;
    }
  }

  std::vector<uint8_t> rootMoves;
  {
    uint64_t t = leg;
    while (t) {
      uint8_t sq = uint8_t(__builtin_ctzll(t));
      t &= t - 1;
      rootMoves.push_back(sq);
    }
    std::sort(rootMoves.begin(), rootMoves.end(), [&](uint8_t a, uint8_t b) {
      return STATIC_W[varId][a] > STATIC_W[varId][b];
    });
  }

  int budgetCap = cfg.budgetMs < 180 ? 12 : (cfg.budgetMs < 450 ? 14 : (cfg.budgetMs < 1200 ? 17 : cfg.exactThresh));
  int effExactThresh = std::min(cfg.exactThresh, budgetCap);
  bool exact = (empties <= effExactThresh);

  auto t0 = std::chrono::steady_clock::now();
  double effBudget = (rootMoves.size() <= 1) ? std::min(double(cfg.budgetMs), 320.0) : (cfg.budgetMs * (exact ? 0.90 : 0.86));

  SearchContext ctx;
  ctx.varId = varId;
  ctx.playable = playable;
  ctx.playableCount = PLAYABLE_COUNT[varId];
  ctx.cfg = cfg;
  ctx.t0 = t0;
  ctx.budgetMs = effBudget;
  for (int sq = 0; sq < 64; sq++) {
    g_tlHistory[varId][sq] >>= 1;
    ctx.history[sq] = g_tlHistory[varId][sq];
  }

  PatState rootPS;
  initPatState(rootPS, bClean, wClean, varId);

  // Pre-Endgame Shallow IDDFS Ordering (when exact && empties >= 12 && rootMoves.size() > 1)
  if (exact && empties >= 12 && rootMoves.size() > 1 && effBudget >= 80.0) {
    SearchContext preCtx;
    preCtx.varId = varId;
    preCtx.playable = playable;
    preCtx.playableCount = PLAYABLE_COUNT[varId];
    preCtx.cfg = cfg;
    preCtx.t0 = t0;
    preCtx.budgetMs = std::min(effBudget * 0.08, 180.0);

    int preMaxD = std::min(6, empties - 6);
    std::vector<int> preScores(rootMoves.size(), -999999);
    for (int pd = 2; pd <= preMaxD && !preCtx.abort; pd += 2) {
      for (size_t i = 0; i < rootMoves.size() && !preCtx.abort; i++) {
        uint8_t sq = rootMoves[i];
        uint64_t mv = 1ULL << sq;
        uint64_t fl = bbFlip(mv, me, opp);
        PatState ps = rootPS;
        patApplyMove(ps, varId, sq, fl, meIsBlack);
        int sc = -preCtx.searchMid(opp & ~fl, me | mv | fl, empties - 1, pd - 1, -1000000, 1000000, false, 1, sq, !meIsBlack, ps);
        if (!preCtx.abort) preScores[i] = sc;
      }
    }
    std::vector<int> pIdx(rootMoves.size());
    for (size_t i = 0; i < pIdx.size(); i++) pIdx[i] = int(i);
    std::sort(pIdx.begin(), pIdx.end(), [&](int a, int b) { return preScores[a] > preScores[b]; });
    std::vector<uint8_t> sortedMoves(rootMoves.size());
    for (size_t i = 0; i < pIdx.size(); i++) sortedMoves[i] = rootMoves[pIdx[i]];
    rootMoves.swap(sortedMoves);
    ctx.nodes += preCtx.nodes;
  }

  int hw = int(std::thread::hardware_concurrency());
  int numThreads = threadsOverride > 0 ? threadsOverride : std::min(4, std::max(1, hw));
  if (rootMoves.size() <= 1 || empties <= 8 || effBudget < 80.0) numThreads = 1;

  std::atomic<bool> stopHelpers{false};
  std::atomic<uint64_t> helperNodes{0};
  std::vector<std::thread> helpers;

  // V5 Improved Lazy SMP helper threads (full root IDDFS with rotated move order)
  for (int tid = 1; tid < numThreads; tid++) {
    helpers.emplace_back([&, tid]() {
      SearchContext hctx;
      hctx.varId = varId;
      hctx.playable = playable;
      hctx.playableCount = PLAYABLE_COUNT[varId];
      hctx.cfg = cfg;
      hctx.t0 = t0;
      hctx.budgetMs = effBudget * 0.92;
      hctx.localStop = &stopHelpers;

      if (exact) {
        int idx = tid % int(rootMoves.size());
        for (int pass = 0; pass < int(rootMoves.size()) && !hctx.abort; pass++) {
          uint8_t sq = rootMoves[(idx + pass) % rootMoves.size()];
          uint64_t mv = 1ULL << sq;
          uint64_t fl = bbFlip(mv, me, opp);
          hctx.solveExact(opp & ~fl, me | mv | fl, empties - 1, -hctx.playableCount, hctx.playableCount, false, 1);
        }
      } else {
        for (int d = 1 + (tid & 1); d <= cfg.maxDepth && !hctx.abort; d++) {
          int startIdx = tid % int(rootMoves.size());
          for (size_t pass = 0; pass < rootMoves.size() && !hctx.abort; pass++) {
            uint8_t sq = rootMoves[(startIdx + pass) % rootMoves.size()];
            uint64_t mv = 1ULL << sq;
            uint64_t fl = bbFlip(mv, me, opp);
            PatState hps = rootPS;
            patApplyMove(hps, varId, sq, fl, meIsBlack);
            hctx.searchMid(opp & ~fl, me | mv | fl, empties - 1, d - 1, -1000000, 1000000, false, 1, sq, !meIsBlack, hps);
          }
        }
      }
      helperNodes.fetch_add(hctx.nodes, std::memory_order_relaxed);
    });
  }

  std::vector<int> rootScores(rootMoves.size(), exact ? -64 : -999999);
  std::vector<bool> hasScore(rootMoves.size(), false);
  uint8_t bestSq = rootMoves[0];
  int bestScore = -1000000000;
  int completedDepth = 0;

  if (exact) {
    int alpha = -ctx.playableCount;
    int beta = ctx.playableCount;

    if (empties >= 15 && effBudget >= 150.0 && rootMoves.size() > 1) {
      int wld = ctx.solveExact(me, opp, empties, -1, 1, false, 0);
      if (!ctx.abort) {
        if (wld > 0) { alpha = 1; }
        else if (wld < 0) { beta = -1; }
        else { alpha = 0; beta = 0; }
      } else {
        ctx.abort = false;
      }
    }

    for (size_t i = 0; i < rootMoves.size(); i++) {
      if (ctx.shouldAbort()) break;
      uint8_t sq = rootMoves[i];
      uint64_t mv = 1ULL << sq;
      uint64_t fl = bbFlip(mv, me, opp);
      uint64_t nMe = me | mv | fl;
      uint64_t nOpp = opp & ~fl;
      int raw;
      if (i == 0) {
        raw = -ctx.solveExact(nOpp, nMe, empties - 1, -beta, -alpha, false, 1);
      } else {
        raw = -ctx.solveExact(nOpp, nMe, empties - 1, -alpha - 1, -alpha, false, 1);
        if (!ctx.abort && raw > alpha && raw < beta) {
          raw = -ctx.solveExact(nOpp, nMe, empties - 1, -beta, -raw, false, 1);
        }
      }
      if (ctx.abort) break;
      rootScores[i] = raw;
      hasScore[i] = true;
      if (raw > bestScore) {
        bestScore = raw;
        bestSq = sq;
      }
      if (raw > alpha) alpha = raw;
    }
    completedDepth = empties;
  } else {
    double lastDur = 0.0;
    std::vector<int> order(rootMoves.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = int(i);
    int stableBestCount = 0;

    for (int d = 1; d <= cfg.maxDepth; d++) {
      auto ts = std::chrono::steady_clock::now();
      double elapsedSoFar = std::chrono::duration<double, std::milli>(ts - t0).count();
      if (d > 1 && effBudget - elapsedSoFar < 1.25 * lastDur) break;

      // V5 Dynamic Early Exit if best move has been rock-solid for 3+ depths with a large margin
      if (d >= 7 && stableBestCount >= 3 && elapsedSoFar > effBudget * 0.60 && rootMoves.size() > 1) {
        int secondBest = -999999;
        for (size_t i = 0; i < rootMoves.size(); i++) {
          if (rootMoves[i] != bestSq && hasScore[i] && rootScores[i] > secondBest) {
            secondBest = rootScores[i];
          }
        }
        if (bestScore - secondBest >= 220) break;
      }

      std::sort(order.begin(), order.end(), [&](int a, int b) {
        bool ba = (rootMoves[a] == bestSq);
        bool bb = (rootMoves[b] == bestSq);
        if (ba != bb) return ba;
        int sa = hasScore[a] ? rootScores[a] : STATIC_W[varId][rootMoves[a]];
        int sb = hasScore[b] ? rootScores[b] : STATIC_W[varId][rootMoves[b]];
        return sa > sb;
      });

      int delta = cfg.code >= 5 ? 85 : 105;
      int alpha = (d >= 5 && std::abs(bestScore) < TERM_BASE) ? (bestScore - delta) : -1000000000;
      int beta = (d >= 5 && std::abs(bestScore) < TERM_BASE) ? (bestScore + delta) : 1000000000;

      std::vector<int> iterScores = rootScores;
      std::vector<bool> iterHas = hasScore;
      uint8_t iterBestSq = bestSq;
      int iterBest = -1000000000;
      int expandSteps = 0;

      for (;;) {
        int curAlpha = alpha;
        iterBest = -1000000000;
        bool abortedThisPass = false;
        for (size_t idx = 0; idx < order.size(); idx++) {
          int mi = order[idx];
          uint8_t sq = rootMoves[mi];
          uint64_t mv = 1ULL << sq;
          uint64_t fl = bbFlip(mv, me, opp);
          uint64_t nMe = me | mv | fl;
          uint64_t nOpp = opp & ~fl;
          PatState ps = rootPS;
          patApplyMove(ps, varId, sq, fl, meIsBlack);
          int raw;
          if (idx == 0 || alpha <= -900000000) {
            raw = -ctx.searchMid(nOpp, nMe, empties - 1, d - 1, -beta, -curAlpha, false, 1, sq, !meIsBlack, ps);
          } else {
            raw = -ctx.searchMid(nOpp, nMe, empties - 1, d - 1, -curAlpha - 1, -curAlpha, false, 1, sq, !meIsBlack, ps);
            if (!ctx.abort && raw > curAlpha && raw < beta) {
              raw = -ctx.searchMid(nOpp, nMe, empties - 1, d - 1, -beta, -raw, false, 1, sq, !meIsBlack, ps);
            }
          }
          if (ctx.abort) { abortedThisPass = true; break; }
          iterScores[mi] = raw;
          iterHas[mi] = true;
          if (raw > iterBest) { iterBest = raw; iterBestSq = sq; }
          if (raw > curAlpha) curAlpha = raw;
        }
        if (abortedThisPass) break;
        if (alpha > -900000000 && iterBest <= alpha) {
          expandSteps++;
          if (expandSteps >= 3) alpha = -1000000000;
          else { delta *= 2; alpha = iterBest - delta; }
        } else if (beta < 900000000 && iterBest >= beta) {
          expandSteps++;
          if (expandSteps >= 3) beta = 1000000000;
          else { delta *= 2; beta = iterBest + delta; }
        } else {
          break;
        }
      }

      if (ctx.abort) break;
      if (iterBestSq == bestSq) {
        stableBestCount++;
      } else {
        stableBestCount = 0;
        if (d >= 5 && rootMoves.size() > 1) {
          ctx.budgetMs = std::min(double(cfg.budgetMs) * 0.94, effBudget * 1.20);
        }
      }

      rootScores = iterScores;
      hasScore = iterHas;
      bestSq = iterBestSq;
      bestScore = iterBest;
      completedDepth = d;
      lastDur = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts).count();
      if (std::abs(bestScore) >= TERM_BASE) break;
    }
  }

  for (int sq = 0; sq < 64; sq++) {
    g_tlHistory[varId][sq] = ctx.history[sq];
  }

  stopHelpers.store(true, std::memory_order_relaxed);
  for (auto& th : helpers) th.join();

  auto t1 = std::chrono::steady_clock::now();
  int elapsedMs = std::max(1, int(std::round(std::chrono::duration<double, std::milli>(t1 - t0).count())));
  uint64_t totalNodes = ctx.nodes + helperNodes.load(std::memory_order_relaxed);

  out.exact = exact;
  out.depth = completedDepth;
  out.threads = numThreads;
  out.nodes = totalNodes;
  out.ms = elapsedMs;
  out.nps = (totalNodes * 1000ULL) / uint64_t(elapsedMs);

  for (size_t i = 0; i < rootMoves.size(); i++) {
    RankedMoveResult rm;
    rm.sq = rootMoves[i];
    rm.raw = hasScore[i] ? rootScores[i] : (exact ? -ctx.playableCount : STATIC_W[varId][rootMoves[i]] - 10000);
    rm.isBest = (rootMoves[i] == bestSq);
    rm.pv = extractPV(me, opp, varId, rootMoves[i], exact);
    out.ranked.push_back(std::move(rm));
  }
  std::sort(out.ranked.begin(), out.ranked.end(), [](const RankedMoveResult& a, const RankedMoveResult& b) {
    if (a.isBest != b.isBest) return a.isBest;
    return a.raw > b.raw;
  });
  return out;
}

static std::string resultToJson(const SearchResult& res) {
  std::ostringstream ss;
  ss << "{\"exact\":" << (res.exact ? "true" : "false")
     << ",\"depth\":" << res.depth
     << ",\"threads\":" << res.threads
     << ",\"nodes\":" << res.nodes
     << ",\"ms\":" << res.ms
     << ",\"nps\":" << res.nps
     << ",\"ranked\":[";
  for (size_t i = 0; i < res.ranked.size(); i++) {
    if (i > 0) ss << ",";
    const auto& r = res.ranked[i];
    ss << "{\"sq\":" << r.sq << ",\"raw\":" << r.raw << ",\"isBest\":" << (r.isBest ? "true" : "false") << ",\"pv\":[";
    for (size_t j = 0; j < r.pv.size(); j++) {
      if (j > 0) ss << ",";
      ss << r.pv[j];
    }
    ss << "]}";
  }
  ss << "]}";
  return ss.str();
}

} // namespace ryanmorph
