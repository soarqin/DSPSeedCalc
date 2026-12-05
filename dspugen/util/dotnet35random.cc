/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#include "dotnet35random.hh"

#include <cstdlib>
#include <limits>

namespace dspugen::util {

namespace {

constexpr int kMbig = std::numeric_limits<int>::max();

#if defined(__AVX2__) || defined(__wasm_simd128__)
// Closed-form affine coefficients mod M = 2^31 - 1 combining the 54-step
// Fibonacci initialization, 4 constructor warmup passes, and 1 advance pass
// (yielding the first 55 outputs directly in seedArray[0..54]).
//
// When num = 161803398 - |seed| < 0, seedArray[54] = num = x0 - M is negative
// during Pass 1, which can trigger 32-bit signed overflow at k = 23 (delta -2)
// and/or underflow at k = 54 (delta +2). Excluding 4 exact algebraic corner
// cases (8 seeds out of 2^32, handled by exactFallback), every other seed hits
// one of the 4 exact constant offset tables kCtorB[mode].
alignas(32) constexpr std::uint32_t kCtorA[56] = {
    1188866975u, 104619035u, 98506040u, 1930160261u, 460453760u, 553521130u, 63590247u, 189300646u,
    2096129061u, 874292181u, 54853122u, 1980180053u, 936932544u, 1872836162u, 1341373866u, 1880796673u,
    473778584u, 1191700092u, 618301335u, 2004849740u, 339991764u, 1745104951u, 2018659723u, 1545732565u,
    1475386933u, 602213603u, 1199248118u, 1468718941u, 1616370667u, 859742094u, 1139263613u, 1921171685u,
    66267226u, 504025477u, 220875322u, 1591607876u, 78102882u, 500258362u, 1616274511u, 1465625193u,
    1210379790u, 1429286003u, 34827042u, 1255212761u, 1240628129u, 1129614624u, 69397912u, 1598352793u,
    1106606583u, 2067773716u, 1943511657u, 526938082u, 1059763507u, 18725188u, 292892799u, 0u,
};

alignas(32) constexpr std::uint32_t kCtorB[4][56] = {
    {
        1642498050u, 1133811092u, 893560685u, 904300578u, 297125879u, 1702316819u, 1776990684u, 2108790567u,
        1745207198u, 1046162790u, 1432102142u, 1221434926u, 886731239u, 683739305u, 420875050u, 494680805u,
        680303161u, 902402616u, 178858672u, 1524056686u, 150472389u, 707565357u, 1788348234u, 1480605809u,
        1844568867u, 1841298860u, 1029872642u, 425925259u, 1024745864u, 386575130u, 2092574539u, 1693398327u,
        1712034442u, 50447299u, 1163472598u, 1560973921u, 1878880130u, 1172661582u, 2101977896u, 909631672u,
        1903542908u, 1732192546u, 1122939914u, 648189864u, 1467323024u, 280686209u, 853356781u, 1395464540u,
        1645131905u, 1904093005u, 50667664u, 759676291u, 2073281792u, 2029883800u, 1018694416u, 0u,
    },
    {
        1642498050u, 1133811092u, 893560683u, 904300578u, 297125879u, 1702316819u, 1776990684u, 2108790567u,
        1745207198u, 1046162778u, 1432102142u, 1221434926u, 886731239u, 683739305u, 420875050u, 494680805u,
        680303141u, 902402616u, 178858672u, 1524056686u, 150472389u, 707565357u, 1788348234u, 1480605801u,
        1844568867u, 1841298860u, 1029872644u, 425925259u, 1024745864u, 386575130u, 2092574539u, 1693398327u,
        1712034442u, 50447313u, 1163472598u, 1560973921u, 1878880130u, 1172661582u, 2101977896u, 909631672u,
        1903542938u, 1732192546u, 1122939914u, 648189864u, 1467323024u, 280686209u, 853356781u, 1395464560u,
        1645131905u, 1904093005u, 50667662u, 759676291u, 2073281792u, 2029883800u, 1018694418u, 0u,
    },
    {
        1642498050u, 1133811092u, 893560671u, 904300578u, 297125879u, 1702316819u, 1776990684u, 2108790567u,
        1745207198u, 1046162760u, 1432102142u, 1221434926u, 886731239u, 683739305u, 420875050u, 494680805u,
        680303141u, 902402616u, 178858672u, 1524056688u, 150472389u, 707565357u, 1788348234u, 1480605807u,
        1844568867u, 1841298860u, 1029872658u, 425925259u, 1024745864u, 386575130u, 2092574539u, 1693398327u,
        1712034442u, 50447341u, 1163472598u, 1560973921u, 1878880130u, 1172661582u, 2101977896u, 909631672u,
        1903542948u, 1732192546u, 1122939914u, 648189862u, 1467323024u, 280686209u, 853356781u, 1395464550u,
        1645131905u, 1904093005u, 50667646u, 759676291u, 2073281792u, 2029883800u, 1018694416u, 0u,
    },
    {
        1642498050u, 1133811092u, 893560669u, 904300578u, 297125879u, 1702316819u, 1776990684u, 2108790567u,
        1745207198u, 1046162748u, 1432102142u, 1221434926u, 886731239u, 683739305u, 420875050u, 494680805u,
        680303121u, 902402616u, 178858672u, 1524056688u, 150472389u, 707565357u, 1788348234u, 1480605799u,
        1844568867u, 1841298860u, 1029872660u, 425925259u, 1024745864u, 386575130u, 2092574539u, 1693398327u,
        1712034442u, 50447355u, 1163472598u, 1560973921u, 1878880130u, 1172661582u, 2101977896u, 909631672u,
        1903542978u, 1732192546u, 1122939914u, 648189862u, 1467323024u, 280686209u, 853356781u, 1395464570u,
        1645131905u, 1904093005u, 50667644u, 759676291u, 2073281792u, 2029883800u, 1018694418u, 0u,
    },
};

inline std::uint32_t modMersenne64(std::uint64_t p) {
    std::uint64_t t = (p & 0x7FFFFFFFull) + (p >> 31);
    if (t >= 0x7FFFFFFFull) t -= 0x7FFFFFFFull;
    return static_cast<std::uint32_t>(t);
}
#endif

// Exact reference fallback used on non-SIMD builds and for the 8 algebraic
// corner-case seeds out of 2^32 where Pass 1 produces M or -1.
void initSeedArrayExact(int seedArray[56], int num) {
    seedArray[54] = num;
    seedArray[55] = 0;
    int num2 = 1;
    int num3 = 0;
    for (int i = 1; i < 55; i++) {
        num3 += 21;
        if (num3 >= 55) num3 -= 55;
        seedArray[num3 - 1] = num2;
        int nextNum2 = num - num2;
        nextNum2 += kMbig & -static_cast<int>(nextNum2 < 0);
        num = num2;
        num2 = nextNum2;
    }
    for (int pass = 0; pass < 5; ++pass) {
        for (int k = 0; k < 24; ++k) {
            int value = static_cast<int>(static_cast<std::uint32_t>(seedArray[k]) -
                                         static_cast<std::uint32_t>(seedArray[k + 31]));
            seedArray[k] = value + (kMbig & -static_cast<int>(value < 0));
        }
        for (int k = 24; k < 55; ++k) {
            int value = static_cast<int>(static_cast<std::uint32_t>(seedArray[k]) -
                                         static_cast<std::uint32_t>(seedArray[k - 24]));
            seedArray[k] = value + (kMbig & -static_cast<int>(value < 0));
        }
    }
}

#if defined(__AVX2__)
inline __m256i subWrap8(__m256i a, __m256i b, __m256i vMbig) {
    const __m256i v = _mm256_sub_epi32(a, b);
    const __m256i mask = _mm256_srai_epi32(v, 31);
    return _mm256_add_epi32(v, _mm256_and_si256(mask, vMbig));
}

// Computes 8 consecutive first-batch outputs (kCtorA[base..base+7]*x0 + bTable) mod (2^31 - 1).
inline __m256i ctorVec8(int base, const std::uint32_t *bTable,
                        __m256i vX0, __m256i vM64, __m256i vMbig) {
    const __m256i a8 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kCtorA + base));
    const __m256i b8 = _mm256_load_si256(reinterpret_cast<const __m256i *>(bTable + base));
    const __m256i pEven = _mm256_add_epi64(
        _mm256_mul_epu32(a8, vX0),
        _mm256_and_si256(b8, vM64));
    const __m256i pOdd = _mm256_add_epi64(
        _mm256_mul_epu32(_mm256_srli_epi64(a8, 32), vX0),
        _mm256_srli_epi64(b8, 32));
    const __m256i tEven = _mm256_add_epi64(
        _mm256_and_si256(pEven, vM64), _mm256_srli_epi64(pEven, 31));
    const __m256i tOdd = _mm256_add_epi64(
        _mm256_and_si256(pOdd, vM64), _mm256_srli_epi64(pOdd, 31));
    const __m256i t8 = _mm256_or_si256(tEven, _mm256_slli_epi64(tOdd, 32));
    // Every t in [0, 2*M - 2]: subtracting M yields sign bit 1 iff t < M.
    return subWrap8(t8, vMbig, vMbig);
}

// Builds [a[7], b[0], b[1], b[2], b[3], b[4], b[5], b[6]] in 2 vector ops.
inline __m256i shiftJoin1(__m256i a, __m256i b) {
    const __m256i t = _mm256_permute2x128_si256(a, b, 0x21);
    return _mm256_alignr_epi8(b, t, 12);
}

inline void advancePassAvx2(__m256i &v0, __m256i &v1, __m256i &v2,
                            __m256i &v3, __m256i &v4, __m256i &v5,
                            __m256i &v6, __m256i vMbig) {
    // Range 1: indices 0..23 -= indices 31..54 (disjoint from 0..23).
    const __m256i b0 = shiftJoin1(v3, v4);
    const __m256i b1 = shiftJoin1(v4, v5);
    const __m256i b2 = shiftJoin1(v5, v6);
    v0 = subWrap8(v0, b0, vMbig);
    v1 = subWrap8(v1, b1, vMbig);
    v2 = subWrap8(v2, b2, vMbig);
    // Range 2: indices 24..54 -= indices 0..30 (exact 8-lane alignment).
    v3 = subWrap8(v3, v0, vMbig);
    v4 = subWrap8(v4, v1, vMbig);
    v5 = subWrap8(v5, v2, vMbig);
    v6 = subWrap8(v6, v3, vMbig);
}
#elif defined(__wasm_simd128__)
inline v128_t subWrap4(v128_t a, v128_t b, v128_t vMbig) {
    const v128_t v = wasm_i32x4_sub(a, b);
    const v128_t mask = wasm_i32x4_shr(v, 31);
    return wasm_i32x4_add(v, wasm_v128_and(mask, vMbig));
}

inline v128_t ctorVec4(int base, const std::uint32_t *bTable,
                       v128_t vX0, v128_t vM64, v128_t vMbig) {
    const v128_t a4 = wasm_v128_load(kCtorA + base);
    const v128_t b4 = wasm_v128_load(bTable + base);
    const v128_t pLo = wasm_i64x2_add(
        wasm_u64x2_extmul_low_u32x4(a4, vX0),
        wasm_u64x2_extend_low_u32x4(b4));
    const v128_t pHi = wasm_i64x2_add(
        wasm_u64x2_extmul_high_u32x4(a4, vX0),
        wasm_u64x2_extend_high_u32x4(b4));
    const v128_t tLo = wasm_i64x2_add(
        wasm_v128_and(pLo, vM64), wasm_u64x2_shr(pLo, 31));
    const v128_t tHi = wasm_i64x2_add(
        wasm_v128_and(pHi, vM64), wasm_u64x2_shr(pHi, 31));
    const v128_t t4 = wasm_i32x4_shuffle(tLo, tHi, 0, 2, 4, 6);
    return subWrap4(t4, vMbig, vMbig);
}

inline void advancePassWasmRegs(v128_t &w0, v128_t &w1, v128_t &w2, v128_t &w3,
                                v128_t &w4, v128_t &w5, v128_t &w6, v128_t &w7,
                                v128_t &w8, v128_t &w9, v128_t &w10, v128_t &w11,
                                v128_t &w12, v128_t &w13, v128_t vMbig) {
    w0 = subWrap4(w0, wasm_i32x4_shuffle(w7, w8, 3, 4, 5, 6), vMbig);
    w1 = subWrap4(w1, wasm_i32x4_shuffle(w8, w9, 3, 4, 5, 6), vMbig);
    w2 = subWrap4(w2, wasm_i32x4_shuffle(w9, w10, 3, 4, 5, 6), vMbig);
    w3 = subWrap4(w3, wasm_i32x4_shuffle(w10, w11, 3, 4, 5, 6), vMbig);
    w4 = subWrap4(w4, wasm_i32x4_shuffle(w11, w12, 3, 4, 5, 6), vMbig);
    w5 = subWrap4(w5, wasm_i32x4_shuffle(w12, w13, 3, 4, 5, 6), vMbig);
    w6 = subWrap4(w6, w0, vMbig);
    w7 = subWrap4(w7, w1, vMbig);
    w8 = subWrap4(w8, w2, vMbig);
    w9 = subWrap4(w9, w3, vMbig);
    w10 = subWrap4(w10, w4, vMbig);
    w11 = subWrap4(w11, w5, vMbig);
    w12 = subWrap4(w12, w6, vMbig);
    w13 = subWrap4(w13, w7, vMbig);
}
#endif

}

DotNet35Random::DotNet35Random(int seed) {
    DSP_INSTRUMENT(
        auto &counters = instrumentation::local();
        ++counters.rngConstructions;
        counters.rngTraceHash ^= static_cast<std::uint32_t>(seed);
        counters.rngTraceHash *= 1099511628211ULL;
    );
    // The reference substitutes int.MaxValue for int.MinValue instead of taking its
    // absolute value, which C++ also leaves undefined for INT_MIN. Verified against
    // System.Random in the reference build's mscorlib.dll:
    //     161803398 - ((Seed == int.MinValue) ? int.MaxValue : Math.Abs(Seed))
    const int num = 161803398 - (seed == std::numeric_limits<int>::min() ? int(MBIG) : std::abs(seed));
#if defined(__AVX2__) || defined(__wasm_simd128__)
    std::uint32_t x0;
    int mode = 0;
    if (num >= 0) {
        x0 = static_cast<std::uint32_t>(num);
    } else {
        x0 = static_cast<std::uint32_t>(num + kMbig);
        const std::uint32_t a23 = modMersenne64(2147483626ull * x0 + 34ull);
        const std::uint32_t a30p = modMersenne64(1150029940ull * x0 + 286696116ull);
        if (((a23 - x0) <= 1u) | ((a30p - x0 - 1u) <= 1u)) {
            initSeedArrayExact(seedArray, num);
            pos = 0;
            return;
        }
        mode = (static_cast<int>(a23 > x0) << 1) | static_cast<int>(a30p > x0);
    }
    const std::uint32_t *bTable = kCtorB[mode];
#if defined(__AVX2__)
    const __m256i vX0 = _mm256_set1_epi64x(static_cast<long long>(x0));
    const __m256i vM64 = _mm256_set1_epi64x(kMbig);
    const __m256i vMbig = _mm256_set1_epi32(kMbig);
    auto *vec = reinterpret_cast<__m256i *>(seedArray);
    _mm256_store_si256(vec + 0, ctorVec8(0, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 1, ctorVec8(8, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 2, ctorVec8(16, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 3, ctorVec8(24, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 4, ctorVec8(32, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 5, ctorVec8(40, bTable, vX0, vM64, vMbig));
    _mm256_store_si256(vec + 6, ctorVec8(48, bTable, vX0, vM64, vMbig));
#else
    const v128_t vX0 = wasm_i32x4_splat(static_cast<int>(x0));
    const v128_t vM64 = wasm_i64x2_splat(kMbig);
    const v128_t vMbig = wasm_i32x4_splat(kMbig);
    for (int base = 0; base < 56; base += 4) {
        wasm_v128_store(seedArray + base, ctorVec4(base, bTable, vX0, vM64, vMbig));
    }
#endif
#else
    initSeedArrayExact(seedArray, num);
#endif
    pos = 0;
}

void DotNet35Random::refill55() {
#if defined(__AVX2__)
    auto *vec = reinterpret_cast<__m256i *>(seedArray);
    __m256i v0 = _mm256_load_si256(vec + 0);
    __m256i v1 = _mm256_load_si256(vec + 1);
    __m256i v2 = _mm256_load_si256(vec + 2);
    __m256i v3 = _mm256_load_si256(vec + 3);
    __m256i v4 = _mm256_load_si256(vec + 4);
    __m256i v5 = _mm256_load_si256(vec + 5);
    __m256i v6 = _mm256_load_si256(vec + 6);
    advancePassAvx2(v0, v1, v2, v3, v4, v5, v6, _mm256_set1_epi32(kMbig));
    _mm256_store_si256(vec + 0, v0);
    _mm256_store_si256(vec + 1, v1);
    _mm256_store_si256(vec + 2, v2);
    _mm256_store_si256(vec + 3, v3);
    _mm256_store_si256(vec + 4, v4);
    _mm256_store_si256(vec + 5, v5);
    _mm256_store_si256(vec + 6, v6);
#elif defined(__wasm_simd128__)
    v128_t w0 = wasm_v128_load(seedArray + 0);
    v128_t w1 = wasm_v128_load(seedArray + 4);
    v128_t w2 = wasm_v128_load(seedArray + 8);
    v128_t w3 = wasm_v128_load(seedArray + 12);
    v128_t w4 = wasm_v128_load(seedArray + 16);
    v128_t w5 = wasm_v128_load(seedArray + 20);
    v128_t w6 = wasm_v128_load(seedArray + 24);
    v128_t w7 = wasm_v128_load(seedArray + 28);
    v128_t w8 = wasm_v128_load(seedArray + 32);
    v128_t w9 = wasm_v128_load(seedArray + 36);
    v128_t w10 = wasm_v128_load(seedArray + 40);
    v128_t w11 = wasm_v128_load(seedArray + 44);
    v128_t w12 = wasm_v128_load(seedArray + 48);
    v128_t w13 = wasm_v128_load(seedArray + 52);
    advancePassWasmRegs(w0, w1, w2, w3, w4, w5, w6, w7,
                        w8, w9, w10, w11, w12, w13, wasm_i32x4_splat(kMbig));
    wasm_v128_store(seedArray + 0, w0);
    wasm_v128_store(seedArray + 4, w1);
    wasm_v128_store(seedArray + 8, w2);
    wasm_v128_store(seedArray + 12, w3);
    wasm_v128_store(seedArray + 16, w4);
    wasm_v128_store(seedArray + 20, w5);
    wasm_v128_store(seedArray + 24, w6);
    wasm_v128_store(seedArray + 28, w7);
    wasm_v128_store(seedArray + 32, w8);
    wasm_v128_store(seedArray + 36, w9);
    wasm_v128_store(seedArray + 40, w10);
    wasm_v128_store(seedArray + 44, w11);
    wasm_v128_store(seedArray + 48, w12);
    wasm_v128_store(seedArray + 52, w13);
#else
    for (int k = 0; k < 24; ++k) {
        int value = static_cast<int>(static_cast<std::uint32_t>(seedArray[k]) -
                                     static_cast<std::uint32_t>(seedArray[k + 31]));
        seedArray[k] = value + (MBIG & -static_cast<int>(value < 0));
    }
    for (int k = 24; k < 55; ++k) {
        int value = static_cast<int>(static_cast<std::uint32_t>(seedArray[k]) -
                                     static_cast<std::uint32_t>(seedArray[k - 24]));
        seedArray[k] = value + (MBIG & -static_cast<int>(value < 0));
    }
#endif
    pos = 0;
}

}
