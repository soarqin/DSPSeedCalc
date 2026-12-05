#include "simplex_noise.hh"

#include "../util/dotnet35random.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#if defined(__AVX2__)
#include <immintrin.h>
#define DSP_HAS_AVX2 1
#define DSP_HAS_SSE2 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define DSP_HAS_WASM_SIMD 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define DSP_HAS_SSE2 1
#endif

namespace dspugen::terrain {

namespace {

inline double zeroIfNegative(double testValue, double contrib) {
#if defined(DSP_HAS_SSE2)
    // Exact equivalent of `(testValue < 0.0) ? 0.0 : contrib` with zero
    // branches: when testValue < 0.0, mask is all-ones and andnot yields +0.0.
    const __m128d t = _mm_set_sd(testValue);
    const __m128d zero = _mm_setzero_pd();
    const __m128d mask = _mm_cmplt_sd(t, zero);
    return _mm_cvtsd_f64(_mm_andnot_pd(mask, _mm_set_sd(contrib)));
#else
    return (testValue < 0.0) ? 0.0 : contrib;
#endif
}

// Branchless floor for finite coordinates in int range (used in 3D noise
// where coordinates are 50/50 positive/negative around the origin).
inline int fastFloorBranchless(double value) {
#if defined(DSP_HAS_AVX2)
    const __m128d v = _mm_set_sd(value);
    return _mm_cvttsd_si32(_mm_floor_sd(v, v));
#elif defined(DSP_HAS_WASM_SIMD)
    return static_cast<int>(std::floor(value));
#else
    const int i = static_cast<int>(value);
    const int adjust = (value < static_cast<double>(i)) ? 1 : 0;
    return i - adjust;
#endif
}

const double F2 = 0.5 * (std::sqrt(3.0) - 1.0);
const double G2 = (3.0 - std::sqrt(3.0)) / 6.0;
constexpr double F3 = 1.0 / 3.0;
constexpr double G3 = 1.0 / 6.0;
constexpr double G3_2 = 2.0 * G3;
constexpr double G3_3 = 3.0 * G3;
const double F4 = (std::sqrt(5.0) - 1.0) / 4.0;
const double G4 = (5.0 - std::sqrt(5.0)) / 20.0;

}

const std::array<SimplexNoise::Grad3, 12> SimplexNoise::grad3 = {{
    {1.0, 1.0, 0.0},
    {-1.0, 1.0, 0.0},
    {1.0, -1.0, 0.0},
    {-1.0, -1.0, 0.0},
    {1.0, 0.0, 1.0},
    {-1.0, 0.0, 1.0},
    {1.0, 0.0, -1.0},
    {-1.0, 0.0, -1.0},
    {0.0, 1.0, 1.0},
    {0.0, -1.0, 1.0},
    {0.0, 1.0, -1.0},
    {0.0, -1.0, -1.0},
}};

const std::array<SimplexNoise::Grad, 32> SimplexNoise::grad4 = {{
    {0.0, 1.0, 1.0, 1.0},
    {0.0, 1.0, 1.0, -1.0},
    {0.0, 1.0, -1.0, 1.0},
    {0.0, 1.0, -1.0, -1.0},
    {0.0, -1.0, 1.0, 1.0},
    {0.0, -1.0, 1.0, -1.0},
    {0.0, -1.0, -1.0, 1.0},
    {0.0, -1.0, -1.0, -1.0},
    {1.0, 0.0, 1.0, 1.0},
    {1.0, 0.0, 1.0, -1.0},
    {1.0, 0.0, -1.0, 1.0},
    {1.0, 0.0, -1.0, -1.0},
    {-1.0, 0.0, 1.0, 1.0},
    {-1.0, 0.0, 1.0, -1.0},
    {-1.0, 0.0, -1.0, 1.0},
    {-1.0, 0.0, -1.0, -1.0},
    {1.0, 1.0, 0.0, 1.0},
    {1.0, 1.0, 0.0, -1.0},
    {1.0, -1.0, 0.0, 1.0},
    {1.0, -1.0, 0.0, -1.0},
    {-1.0, 1.0, 0.0, 1.0},
    {-1.0, 1.0, 0.0, -1.0},
    {-1.0, -1.0, 0.0, 1.0},
    {-1.0, -1.0, 0.0, -1.0},
    {1.0, 1.0, 1.0, 0.0},
    {1.0, 1.0, -1.0, 0.0},
    {1.0, -1.0, 1.0, 0.0},
    {1.0, -1.0, -1.0, 0.0},
    {-1.0, 1.0, 1.0, 0.0},
    {-1.0, 1.0, -1.0, 0.0},
    {-1.0, -1.0, 1.0, 0.0},
    {-1.0, -1.0, -1.0, 0.0},
}};

const std::array<std::uint8_t, 256> SimplexNoise::p = {{
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95,
    96, 53, 194, 233, 7, 225, 140, 36, 103, 30,
    69, 142, 8, 99, 37, 240, 21, 10, 23, 190,
    6, 148, 247, 120, 234, 75, 0, 26, 197, 62,
    94, 252, 219, 203, 117, 35, 11, 32, 57, 177,
    33, 88, 237, 149, 56, 87, 174, 20, 125, 136,
    171, 168, 68, 175, 74, 165, 71, 134, 139, 48,
    27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
    60, 211, 133, 230, 220, 105, 92, 41, 55, 46,
    245, 40, 244, 102, 143, 54, 65, 25, 63, 161,
    1, 216, 80, 73, 209, 76, 132, 187, 208, 89,
    18, 169, 200, 196, 135, 130, 116, 188, 159, 86,
    164, 100, 109, 198, 173, 186, 3, 64, 52, 217,
    226, 250, 124, 123, 5, 202, 38, 147, 118, 126,
    255, 82, 85, 212, 207, 206, 59, 227, 47, 16,
    58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
    119, 248, 152, 2, 44, 154, 163, 70, 221, 153,
    101, 155, 167, 43, 172, 9, 129, 22, 39, 253,
    19, 98, 108, 110, 79, 113, 224, 232, 178, 185,
    112, 104, 218, 246, 97, 228, 251, 34, 242, 193,
    238, 210, 144, 12, 191, 179, 162, 241, 81, 51,
    145, 235, 249, 14, 239, 107, 49, 192, 214, 31,
    181, 199, 106, 157, 184, 84, 204, 176, 115, 121,
    50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
    222, 114, 67, 29, 24, 72, 243, 141, 128, 195,
    78, 66, 215, 61, 156, 180,
}};

int SimplexNoise::fastFloor(double value) {
    auto result = static_cast<int>(value);
    return value < static_cast<double>(result) ? result - 1 : result;
}

double SimplexNoise::dot(const Grad3 &gradient, double x, double y) {
    return gradient.x * x + gradient.y * y;
}

double SimplexNoise::dot(const Grad3 &gradient, double x, double y, double z) {
    return gradient.x * x + gradient.y * y + gradient.z * z;
}

double SimplexNoise::dot(const Grad &gradient, double x, double y, double z,
                         double w) {
    return gradient.x * x + gradient.y * y + gradient.z * z + gradient.w * w;
}

SimplexNoise::SimplexNoise() {
    initMember();
}

SimplexNoise::SimplexNoise(int seed) {
    initMember(seed);
}

void SimplexNoise::init(int seed) {
    initMember(seed);
}

void SimplexNoise::initMember() {
    for (int i = 0; i < 256; ++i) {
        const auto value = p[static_cast<std::size_t>(i)];
        const auto mod12 = static_cast<std::uint8_t>(value % 12);
        perm[static_cast<std::size_t>(i)] = value;
        perm[static_cast<std::size_t>(i + 256)] = value;
        permMod12[static_cast<std::size_t>(i)] = mod12;
        permMod12[static_cast<std::size_t>(i + 256)] = mod12;
    }
}

void SimplexNoise::initMember(int seed) {
    struct CachedPermutation {
        bool valid = false;
        int seed = 0;
        std::array<std::uint8_t, 512> perm{};
        std::array<std::uint8_t, 512> permMod12{};
    };
    static thread_local std::array<CachedPermutation, 8> cache{};
    static thread_local std::size_t nextSlot = 0;
    for (const auto &entry: cache) {
        if (!entry.valid || entry.seed != seed) continue;
        perm = entry.perm;
        permMod12 = entry.permMod12;
        return;
    }

    std::array<std::uint8_t, 256> shuffled{};
    for (int i = 0; i < 256; ++i)
        shuffled[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(i);

    util::DotNet35Random random(seed);
    for (int j = 0; j < 256; ++j) {
        int num = random.next(0, 256);
        auto &current = shuffled[static_cast<std::size_t>(j)];
        auto &other = shuffled[static_cast<std::size_t>(num)];
        auto value = current;
        current = other;
        other = value;
    }
    for (int k = 0; k < 256; ++k) {
        const auto value = shuffled[static_cast<std::size_t>(k)];
        const auto mod12 = static_cast<std::uint8_t>(value % 12);
        perm[static_cast<std::size_t>(k)] = value;
        perm[static_cast<std::size_t>(k + 256)] = value;
        permMod12[static_cast<std::size_t>(k)] = mod12;
        permMod12[static_cast<std::size_t>(k + 256)] = mod12;
    }
    auto &entry = cache[nextSlot];
    entry.valid = true;
    entry.seed = seed;
    entry.perm = perm;
    entry.permMod12 = permMod12;
    nextSlot = (nextSlot + 1) % cache.size();
}

double SimplexNoise::Noise(double xin) const {
    int num = fastFloor(xin);
    int num2 = num + 1;
    double num3 = xin - static_cast<double>(num);
    double num4 = num3 - 1.0;
    double num5 = 1.0 - num3 * num3;
    double num6 = num5 * num5;
    double num7 = num6 * num6 * grad3[static_cast<std::size_t>(perm[static_cast<std::size_t>(num & 0xff)] & 7)].x * num3;
    double num8 = 1.0 - num4 * num4;
    double num9 = num8 * num8;
    double num10 = num9 * num9 * grad3[static_cast<std::size_t>(perm[static_cast<std::size_t>(num2 & 0xff)] & 7)].x * num4;
    return (num7 + num10 - 0.0) * 3.1604938271604;
}

double SimplexNoise::Noise(double xin, double yin) const {
    double num = (xin + yin) * F2;
    int num2 = fastFloor(xin + num);
    int num3 = fastFloor(yin + num);
    double num4 = static_cast<double>(num2 + num3) * G2;
    double num5 = static_cast<double>(num2) - num4;
    double num6 = static_cast<double>(num3) - num4;
    double num7 = xin - num5;
    double num8 = yin - num6;
    int num9;
    int num10;
    if (num7 > num8) {
        num9 = 1;
        num10 = 0;
    } else {
        num9 = 0;
        num10 = 1;
    }
    double num11 = num7 - static_cast<double>(num9) + G2;
    double num12 = num8 - static_cast<double>(num10) + G2;
    double num13 = num7 - 1.0 + 2.0 * G2;
    double num14 = num8 - 1.0 + 2.0 * G2;
    int num15 = num2 & 0xff;
    int num16 = num3 & 0xff;
    int num17 = permMod12[static_cast<std::size_t>(num15 + perm[static_cast<std::size_t>(num16)])];
    int num18 = permMod12[static_cast<std::size_t>(num15 + num9 + perm[static_cast<std::size_t>(num16 + num10)])];
    int num19 = permMod12[static_cast<std::size_t>(num15 + 1 + perm[static_cast<std::size_t>(num16 + 1)])];
    double num20 = 0.5 - num7 * num7 - num8 * num8;
    double num21;
    if (num20 < 0.0) {
        num21 = 0.0;
    } else {
        num20 *= num20;
        num21 = num20 * num20 * dot(grad3[static_cast<std::size_t>(num17)], num7, num8);
    }
    double num22 = 0.5 - num11 * num11 - num12 * num12;
    double num23;
    if (num22 < 0.0) {
        num23 = 0.0;
    } else {
        num22 *= num22;
        num23 = num22 * num22 * dot(grad3[static_cast<std::size_t>(num18)], num11, num12);
    }
    double num24 = 0.5 - num13 * num13 - num14 * num14;
    double num25;
    if (num24 < 0.0) {
        num25 = 0.0;
    } else {
        num24 *= num24;
        num25 = num24 * num24 * dot(grad3[static_cast<std::size_t>(num19)], num13, num14);
    }
    return 70.1475 * (num21 + num23 + num25);
}

double SimplexNoise::Noise(double xin, double yin, double zin) const {
    const double num = (xin + yin + zin) * F3;
    const int num2 = fastFloorBranchless(xin + num);
    const int num3 = fastFloorBranchless(yin + num);
    const int num4 = fastFloorBranchless(zin + num);
    const double num5 = static_cast<double>(num2 + num3 + num4) * G3;
    const double num6 = static_cast<double>(num2) - num5;
    const double num7 = static_cast<double>(num3) - num5;
    const double num8 = static_cast<double>(num4) - num5;
    const double num9 = xin - num6;
    const double num10 = yin - num7;
    const double num11 = zin - num8;
    // Branchless simplex-order rank: avoids 2-3 unpredictable data-dependent
    // branches per call across the 6 equally likely tetrahedra.
    const int xy = num9 >= num10 ? 1 : 0;
    const int yz = num10 >= num11 ? 1 : 0;
    const int xz = num9 >= num11 ? 1 : 0;
    const int num12 = xy & xz;
    const int num13 = (1 - xy) & yz;
    const int num14 = (1 - xz) & (1 - yz);
    const int num15 = xy | xz;
    const int num16 = (1 - xy) | yz;
    const int num17 = (1 - xz) | (1 - yz);
    const double num18 = num9 - static_cast<double>(num12) + G3;
    const double num19 = num10 - static_cast<double>(num13) + G3;
    const double num20 = num11 - static_cast<double>(num14) + G3;
    const double num21 = num9 - static_cast<double>(num15) + G3_2;
    const double num22 = num10 - static_cast<double>(num16) + G3_2;
    const double num23 = num11 - static_cast<double>(num17) + G3_2;
    const double num24 = num9 - 1.0 + G3_3;
    const double num25 = num10 - 1.0 + G3_3;
    const double num26 = num11 - 1.0 + G3_3;
    const int num27 = num2 & 0xff;
    const int num28 = num3 & 0xff;
    const int num29 = num4 & 0xff;
    const auto *pTab = perm.data();
    const auto *pMod = permMod12.data();
    const int num30 = pMod[num27 + pTab[num28 + pTab[num29]]];
    const int num31 = pMod[num27 + num12 + pTab[num28 + num13 + pTab[num29 + num14]]];
    const int num32 = pMod[num27 + num15 + pTab[num28 + num16 + pTab[num29 + num17]]];
    const int num33 = pMod[num27 + 1 + pTab[num28 + 1 + pTab[num29 + 1]]];

    const double t0 = 0.6 - num9 * num9 - num10 * num10 - num11 * num11;
    const double t0sq = t0 * t0;
    const double num35 = zeroIfNegative(
        t0, t0sq * t0sq * dot(grad3[static_cast<std::size_t>(num30)], num9, num10, num11));

    const double t1 = 0.6 - num18 * num18 - num19 * num19 - num20 * num20;
    const double t1sq = t1 * t1;
    const double num37 = zeroIfNegative(
        t1, t1sq * t1sq * dot(grad3[static_cast<std::size_t>(num31)], num18, num19, num20));

    const double t2 = 0.6 - num21 * num21 - num22 * num22 - num23 * num23;
    const double t2sq = t2 * t2;
    const double num39 = zeroIfNegative(
        t2, t2sq * t2sq * dot(grad3[static_cast<std::size_t>(num32)], num21, num22, num23));

    const double t3 = 0.6 - num24 * num24 - num25 * num25 - num26 * num26;
    const double t3sq = t3 * t3;
    const double num41 = zeroIfNegative(
        t3, t3sq * t3sq * dot(grad3[static_cast<std::size_t>(num33)], num24, num25, num26));

    return 32.696434 * (num35 + num37 + num39 + num41);
}

#if defined(DSP_HAS_AVX2)
__m256d SimplexNoise::Noise4xVec(__m256d vx, __m256d vy, __m256d vz) const {
    const __m256d vF3 = _mm256_set1_pd(F3);
    const __m256d vG3 = _mm256_set1_pd(G3);
    const __m256d vG3_2 = _mm256_set1_pd(G3_2);
    const __m256d vG3_3 = _mm256_set1_pd(G3_3);
    const __m256d vOne = _mm256_set1_pd(1.0);
    const __m256d vZero = _mm256_setzero_pd();
    const __m256d v06 = _mm256_set1_pd(0.6);

    const __m256d vs = _mm256_mul_pd(_mm256_add_pd(_mm256_add_pd(vx, vy), vz), vF3);

    const __m256d di = _mm256_floor_pd(_mm256_add_pd(vx, vs));
    const __m256d dj = _mm256_floor_pd(_mm256_add_pd(vy, vs));
    const __m256d dk = _mm256_floor_pd(_mm256_add_pd(vz, vs));

    const __m128i vi = _mm256_cvttpd_epi32(di);
    const __m128i vj = _mm256_cvttpd_epi32(dj);
    const __m128i vk = _mm256_cvttpd_epi32(dk);

    const __m128i vijk = _mm_add_epi32(_mm_add_epi32(vi, vj), vk);
    const __m256d vt = _mm256_mul_pd(_mm256_cvtepi32_pd(vijk), vG3);

    const __m256d rx0 = _mm256_sub_pd(vx, _mm256_sub_pd(di, vt));
    const __m256d ry0 = _mm256_sub_pd(vy, _mm256_sub_pd(dj, vt));
    const __m256d rz0 = _mm256_sub_pd(vz, _mm256_sub_pd(dk, vt));

    const __m256d mxy = _mm256_cmp_pd(rx0, ry0, _CMP_GE_OQ);
    const __m256d myz = _mm256_cmp_pd(ry0, rz0, _CMP_GE_OQ);
    const __m256d mxz = _mm256_cmp_pd(rx0, rz0, _CMP_GE_OQ);

    const __m256d di1 = _mm256_and_pd(_mm256_and_pd(mxy, mxz), vOne);
    const __m256d dj1 = _mm256_and_pd(_mm256_andnot_pd(mxy, myz), vOne);
    const __m256d dk1 = _mm256_andnot_pd(_mm256_or_pd(mxz, myz), vOne);
    const __m256d di2 = _mm256_and_pd(_mm256_or_pd(mxy, mxz), vOne);
    const __m256d dj2 = _mm256_andnot_pd(_mm256_andnot_pd(myz, mxy), vOne);
    const __m256d dk2 = _mm256_andnot_pd(_mm256_and_pd(mxz, myz), vOne);

    const __m256d rx1 = _mm256_add_pd(_mm256_sub_pd(rx0, di1), vG3);
    const __m256d ry1 = _mm256_add_pd(_mm256_sub_pd(ry0, dj1), vG3);
    const __m256d rz1 = _mm256_add_pd(_mm256_sub_pd(rz0, dk1), vG3);

    const __m256d rx2 = _mm256_add_pd(_mm256_sub_pd(rx0, di2), vG3_2);
    const __m256d ry2 = _mm256_add_pd(_mm256_sub_pd(ry0, dj2), vG3_2);
    const __m256d rz2 = _mm256_add_pd(_mm256_sub_pd(rz0, dk2), vG3_2);

    const __m256d rx3 = _mm256_add_pd(_mm256_sub_pd(rx0, vOne), vG3_3);
    const __m256d ry3 = _mm256_add_pd(_mm256_sub_pd(ry0, vOne), vG3_3);
    const __m256d rz3 = _mm256_add_pd(_mm256_sub_pd(rz0, vOne), vG3_3);

    const int xy = _mm256_movemask_pd(mxy);
    const int yz = _mm256_movemask_pd(myz);
    const int xz = _mm256_movemask_pd(mxz);
    const int i1b = xy & xz;
    const int j1b = (~xy) & yz;
    const int k1b = (~xz) & (~yz);
    const int i2b = xy | xz;
    const int j2b = (~xy) | yz;
    const int k2b = (~xz) | (~yz);

    const __m128i vMaskFF = _mm_set1_epi32(0xff);
    alignas(16) int ia[4], ja[4], ka[4];
    _mm_store_si128(reinterpret_cast<__m128i *>(ia), _mm_and_si128(vi, vMaskFF));
    _mm_store_si128(reinterpret_cast<__m128i *>(ja), _mm_and_si128(vj, vMaskFF));
    _mm_store_si128(reinterpret_cast<__m128i *>(ka), _mm_and_si128(vk, vMaskFF));

    const auto *pTab = perm.data();
    const auto *pMod = permMod12.data();
    std::uint32_t g0Pack = 0, g1Pack = 0, g2Pack = 0, g3Pack = 0;
    for (int lane = 0; lane < 4; ++lane) {
        const int iVal = ia[lane];
        const int jVal = ja[lane];
        const int kVal = ka[lane];
        const int pk0 = pTab[kVal];
        const int pk1 = pTab[kVal + 1];
        const std::uint32_t g0 = pMod[iVal + pTab[jVal + pk0]];
        const std::uint32_t g1 = pMod[iVal + ((i1b >> lane) & 1) +
                                      pTab[jVal + ((j1b >> lane) & 1) +
                                           (((k1b >> lane) & 1) ? pk1 : pk0)]];
        const std::uint32_t g2 = pMod[iVal + ((i2b >> lane) & 1) +
                                      pTab[jVal + ((j2b >> lane) & 1) +
                                           (((k2b >> lane) & 1) ? pk1 : pk0)]];
        const std::uint32_t g3 = pMod[iVal + 1 + pTab[jVal + 1 + pk1]];
        const int shift = lane * 8;
        g0Pack |= g0 << shift;
        g1Pack |= g1 << shift;
        g2Pack |= g2 << shift;
        g3Pack |= g3 << shift;
    }

    // Single-instruction in-register gradient table lookup for all 16 (4x4)
    // corner indices using vpshufb, then exact int8->int32->double widening.
    const __m128i vgAll = _mm_setr_epi32(
        static_cast<int>(g0Pack), static_cast<int>(g1Pack),
        static_cast<int>(g2Pack), static_cast<int>(g3Pack));
    const __m128i kGradX8 = _mm_setr_epi8(
        1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 0, 0, 0, 0);
    const __m128i kGradY8 = _mm_setr_epi8(
        1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 0, 0, 0, 0);
    const __m128i kGradZ8 = _mm_setr_epi8(
        0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 0, 0, 0);
    const __m128i bxAll = _mm_shuffle_epi8(kGradX8, vgAll);
    const __m128i byAll = _mm_shuffle_epi8(kGradY8, vgAll);
    const __m128i bzAll = _mm_shuffle_epi8(kGradZ8, vgAll);

    auto corner = [&](__m256d rx, __m256d ry, __m256d rz,
                      __m128i bx, __m128i by, __m128i bz) {
        const __m256d t = _mm256_sub_pd(
            _mm256_sub_pd(_mm256_sub_pd(v06, _mm256_mul_pd(rx, rx)),
                          _mm256_mul_pd(ry, ry)),
            _mm256_mul_pd(rz, rz));
        const __m256d tsq = _mm256_mul_pd(t, t);
        const __m256d t4 = _mm256_mul_pd(tsq, tsq);
        const __m256d gx = _mm256_cvtepi32_pd(_mm_cvtepi8_epi32(bx));
        const __m256d gy = _mm256_cvtepi32_pd(_mm_cvtepi8_epi32(by));
        const __m256d gz = _mm256_cvtepi32_pd(_mm_cvtepi8_epi32(bz));
        const __m256d dp = _mm256_add_pd(
            _mm256_add_pd(_mm256_mul_pd(gx, rx), _mm256_mul_pd(gy, ry)),
            _mm256_mul_pd(gz, rz));
        const __m256d mask = _mm256_cmp_pd(t, vZero, _CMP_LT_OQ);
        return _mm256_andnot_pd(mask, _mm256_mul_pd(t4, dp));
    };

    const __m256d n0 = corner(rx0, ry0, rz0, bxAll, byAll, bzAll);
    const __m256d n1 = corner(rx1, ry1, rz1,
                              _mm_srli_si128(bxAll, 4),
                              _mm_srli_si128(byAll, 4),
                              _mm_srli_si128(bzAll, 4));
    const __m256d n2 = corner(rx2, ry2, rz2,
                              _mm_srli_si128(bxAll, 8),
                              _mm_srli_si128(byAll, 8),
                              _mm_srli_si128(bzAll, 8));
    const __m256d n3 = corner(rx3, ry3, rz3,
                              _mm_srli_si128(bxAll, 12),
                              _mm_srli_si128(byAll, 12),
                              _mm_srli_si128(bzAll, 12));

    const __m256d sum = _mm256_add_pd(_mm256_add_pd(_mm256_add_pd(n0, n1), n2), n3);
    return _mm256_mul_pd(_mm256_set1_pd(32.696434), sum);
}

__m256d SimplexNoise::Noise3DFBM4vVec(__m256d vx, __m256d vy, __m256d vz,
                                      int nOctaves, double deltaAmp,
                                      double deltaWLen) const {
    return Noise3DFBMInitialAmp4vVec(vx, vy, vz, nOctaves, deltaAmp, deltaWLen,
                                     0.5);
}

__m256d SimplexNoise::Noise3DFBMInitialAmp4vVec(__m256d vx, __m256d vy,
                                                __m256d vz, int nOctaves,
                                                double deltaAmp,
                                                double deltaWLen,
                                                double initialAmp) const {
    __m256d sum = _mm256_setzero_pd();
    double amp = initialAmp;
    const __m256d vWLen = _mm256_set1_pd(deltaWLen);
    for (int i = 0; i < nOctaves; ++i) {
        const __m256d sample = Noise4xVec(vx, vy, vz);
        sum = _mm256_add_pd(sum, _mm256_mul_pd(sample, _mm256_set1_pd(amp)));
        amp *= deltaAmp;
        vx = _mm256_mul_pd(vx, vWLen);
        vy = _mm256_mul_pd(vy, vWLen);
        vz = _mm256_mul_pd(vz, vWLen);
    }
    return sum;
}

void SimplexNoise::RidgedAndFBM3D4vVec(__m256d vx, __m256d vy, __m256d vz,
                                       int nOctaves, double ridgedDeltaAmp,
                                       double ridgedInitialAmp,
                                       double fbmDeltaAmp, double fbmInitialAmp,
                                       double deltaWLen, __m256d &outRidged,
                                       __m256d &outFbm) const {
    __m256d ridged = _mm256_setzero_pd();
    __m256d fbm = _mm256_setzero_pd();
    double ridgedAmp = ridgedInitialAmp;
    double fbmAmp = fbmInitialAmp;
    const __m256d vWLen = _mm256_set1_pd(deltaWLen);
    const __m256d vAbsMask = _mm256_castsi256_pd(_mm256_set1_epi64x(0x7fffffffffffffffLL));
    for (int i = 0; i < nOctaves; ++i) {
        const __m256d sample = Noise4xVec(vx, vy, vz);
        ridged = _mm256_add_pd(
            ridged,
            _mm256_and_pd(_mm256_mul_pd(sample, _mm256_set1_pd(ridgedAmp)), vAbsMask));
        fbm = _mm256_add_pd(fbm, _mm256_mul_pd(sample, _mm256_set1_pd(fbmAmp)));
        ridgedAmp *= ridgedDeltaAmp;
        fbmAmp *= fbmDeltaAmp;
        vx = _mm256_mul_pd(vx, vWLen);
        vy = _mm256_mul_pd(vy, vWLen);
        vz = _mm256_mul_pd(vz, vWLen);
    }
    outRidged = ridged;
    outFbm = fbm;
}
#elif defined(DSP_HAS_WASM_SIMD)
v128_t SimplexNoise::Noise2xVec(v128_t vx, v128_t vy, v128_t vz) const {
    const v128_t vF3 = wasm_f64x2_splat(F3);
    const v128_t vG3 = wasm_f64x2_splat(G3);
    const v128_t vG3_2 = wasm_f64x2_splat(G3_2);
    const v128_t vG3_3 = wasm_f64x2_splat(G3_3);
    const v128_t vOne = wasm_f64x2_splat(1.0);
    const v128_t vZero = wasm_f64x2_splat(0.0);
    const v128_t v06 = wasm_f64x2_splat(0.6);

    const v128_t vs = wasm_f64x2_mul(wasm_f64x2_add(wasm_f64x2_add(vx, vy), vz), vF3);

    const v128_t di = wasm_f64x2_floor(wasm_f64x2_add(vx, vs));
    const v128_t dj = wasm_f64x2_floor(wasm_f64x2_add(vy, vs));
    const v128_t dk = wasm_f64x2_floor(wasm_f64x2_add(vz, vs));

    const v128_t vi = wasm_i32x4_trunc_sat_f64x2_zero(di);
    const v128_t vj = wasm_i32x4_trunc_sat_f64x2_zero(dj);
    const v128_t vk = wasm_i32x4_trunc_sat_f64x2_zero(dk);

    const v128_t vijk = wasm_i32x4_add(wasm_i32x4_add(vi, vj), vk);
    const v128_t vt = wasm_f64x2_mul(wasm_f64x2_convert_low_i32x4(vijk), vG3);

    const v128_t rx0 = wasm_f64x2_sub(vx, wasm_f64x2_sub(di, vt));
    const v128_t ry0 = wasm_f64x2_sub(vy, wasm_f64x2_sub(dj, vt));
    const v128_t rz0 = wasm_f64x2_sub(vz, wasm_f64x2_sub(dk, vt));

    const v128_t mxy = wasm_f64x2_ge(rx0, ry0);
    const v128_t myz = wasm_f64x2_ge(ry0, rz0);
    const v128_t mxz = wasm_f64x2_ge(rx0, rz0);

    // Note: wasm_v128_andnot(a, b) computes (a & ~b).
    const v128_t di1 = wasm_v128_and(wasm_v128_and(mxy, mxz), vOne);
    const v128_t dj1 = wasm_v128_and(wasm_v128_andnot(myz, mxy), vOne);
    const v128_t dk1 = wasm_v128_andnot(vOne, wasm_v128_or(mxz, myz));
    const v128_t di2 = wasm_v128_and(wasm_v128_or(mxy, mxz), vOne);
    const v128_t dj2 = wasm_v128_andnot(vOne, wasm_v128_andnot(mxy, myz));
    const v128_t dk2 = wasm_v128_andnot(vOne, wasm_v128_and(mxz, myz));

    const v128_t rx1 = wasm_f64x2_add(wasm_f64x2_sub(rx0, di1), vG3);
    const v128_t ry1 = wasm_f64x2_add(wasm_f64x2_sub(ry0, dj1), vG3);
    const v128_t rz1 = wasm_f64x2_add(wasm_f64x2_sub(rz0, dk1), vG3);

    const v128_t rx2 = wasm_f64x2_add(wasm_f64x2_sub(rx0, di2), vG3_2);
    const v128_t ry2 = wasm_f64x2_add(wasm_f64x2_sub(ry0, dj2), vG3_2);
    const v128_t rz2 = wasm_f64x2_add(wasm_f64x2_sub(rz0, dk2), vG3_2);

    const v128_t rx3 = wasm_f64x2_add(wasm_f64x2_sub(rx0, vOne), vG3_3);
    const v128_t ry3 = wasm_f64x2_add(wasm_f64x2_sub(ry0, vOne), vG3_3);
    const v128_t rz3 = wasm_f64x2_add(wasm_f64x2_sub(rz0, vOne), vG3_3);

    const int xy = wasm_i64x2_bitmask(mxy);
    const int yz = wasm_i64x2_bitmask(myz);
    const int xz = wasm_i64x2_bitmask(mxz);
    const int i1b = xy & xz;
    const int j1b = (~xy) & yz;
    const int k1b = (~xz) & (~yz);
    const int i2b = xy | xz;
    const int j2b = (~xy) | yz;
    const int k2b = (~xz) | (~yz);

    const int ia0 = wasm_i32x4_extract_lane(vi, 0) & 0xff;
    const int ia1 = wasm_i32x4_extract_lane(vi, 1) & 0xff;
    const int ja0 = wasm_i32x4_extract_lane(vj, 0) & 0xff;
    const int ja1 = wasm_i32x4_extract_lane(vj, 1) & 0xff;
    const int ka0 = wasm_i32x4_extract_lane(vk, 0) & 0xff;
    const int ka1 = wasm_i32x4_extract_lane(vk, 1) & 0xff;

    const auto *pTab = perm.data();
    const auto *pMod = permMod12.data();
    const int pk0_0 = pTab[ka0];
    const int pk0_1 = pTab[ka0 + 1];
    const int pk1_0 = pTab[ka1];
    const int pk1_1 = pTab[ka1 + 1];
    const int g0_0 = pMod[ia0 + pTab[ja0 + pk0_0]];
    const int g0_1 = pMod[ia1 + pTab[ja1 + pk1_0]];
    const int g1_0 = pMod[ia0 + (i1b & 1) + pTab[ja0 + (j1b & 1) + ((k1b & 1) ? pk0_1 : pk0_0)]];
    const int g1_1 = pMod[ia1 + ((i1b >> 1) & 1) + pTab[ja1 + ((j1b >> 1) & 1) + (((k1b >> 1) & 1) ? pk1_1 : pk1_0)]];
    const int g2_0 = pMod[ia0 + (i2b & 1) + pTab[ja0 + (j2b & 1) + ((k2b & 1) ? pk0_1 : pk0_0)]];
    const int g2_1 = pMod[ia1 + ((i2b >> 1) & 1) + pTab[ja1 + ((j2b >> 1) & 1) + (((k2b >> 1) & 1) ? pk1_1 : pk1_0)]];
    const int g3_0 = pMod[ia0 + 1 + pTab[ja0 + 1 + pk0_1]];
    const int g3_1 = pMod[ia1 + 1 + pTab[ja1 + 1 + pk1_1]];

    const v128_t vgAll = wasm_i8x16_make(
        static_cast<std::int8_t>(g0_0), static_cast<std::int8_t>(g0_1),
        static_cast<std::int8_t>(g1_0), static_cast<std::int8_t>(g1_1),
        static_cast<std::int8_t>(g2_0), static_cast<std::int8_t>(g2_1),
        static_cast<std::int8_t>(g3_0), static_cast<std::int8_t>(g3_1),
        0, 0, 0, 0, 0, 0, 0, 0);
    const v128_t kGradX8 = wasm_i8x16_const(1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 0, 0, 0, 0);
    const v128_t kGradY8 = wasm_i8x16_const(1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 0, 0, 0, 0);
    const v128_t kGradZ8 = wasm_i8x16_const(0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 0, 0, 0);
    const v128_t bx16 = wasm_i16x8_extend_low_i8x16(wasm_i8x16_swizzle(kGradX8, vgAll));
    const v128_t by16 = wasm_i16x8_extend_low_i8x16(wasm_i8x16_swizzle(kGradY8, vgAll));
    const v128_t bz16 = wasm_i16x8_extend_low_i8x16(wasm_i8x16_swizzle(kGradZ8, vgAll));
    const v128_t bx01 = wasm_i32x4_extend_low_i16x8(bx16);
    const v128_t by01 = wasm_i32x4_extend_low_i16x8(by16);
    const v128_t bz01 = wasm_i32x4_extend_low_i16x8(bz16);
    const v128_t bx23 = wasm_i32x4_extend_high_i16x8(bx16);
    const v128_t by23 = wasm_i32x4_extend_high_i16x8(by16);
    const v128_t bz23 = wasm_i32x4_extend_high_i16x8(bz16);

    auto corner = [&](v128_t rx, v128_t ry, v128_t rz,
                      v128_t ix, v128_t iy, v128_t iz) {
        const v128_t t = wasm_f64x2_sub(
            wasm_f64x2_sub(wasm_f64x2_sub(v06, wasm_f64x2_mul(rx, rx)),
                           wasm_f64x2_mul(ry, ry)),
            wasm_f64x2_mul(rz, rz));
        const v128_t tsq = wasm_f64x2_mul(t, t);
        const v128_t t4 = wasm_f64x2_mul(tsq, tsq);
        const v128_t gx = wasm_f64x2_convert_low_i32x4(ix);
        const v128_t gy = wasm_f64x2_convert_low_i32x4(iy);
        const v128_t gz = wasm_f64x2_convert_low_i32x4(iz);
        const v128_t dp = wasm_f64x2_add(
            wasm_f64x2_add(wasm_f64x2_mul(gx, rx), wasm_f64x2_mul(gy, ry)),
            wasm_f64x2_mul(gz, rz));
        const v128_t mask = wasm_f64x2_lt(t, vZero);
        return wasm_v128_andnot(wasm_f64x2_mul(t4, dp), mask);
    };

    const v128_t n0 = corner(rx0, ry0, rz0, bx01, by01, bz01);
    const v128_t n1 = corner(rx1, ry1, rz1,
                             wasm_i32x4_shuffle(bx01, bx01, 2, 3, 2, 3),
                             wasm_i32x4_shuffle(by01, by01, 2, 3, 2, 3),
                             wasm_i32x4_shuffle(bz01, bz01, 2, 3, 2, 3));
    const v128_t n2 = corner(rx2, ry2, rz2, bx23, by23, bz23);
    const v128_t n3 = corner(rx3, ry3, rz3,
                             wasm_i32x4_shuffle(bx23, bx23, 2, 3, 2, 3),
                             wasm_i32x4_shuffle(by23, by23, 2, 3, 2, 3),
                             wasm_i32x4_shuffle(bz23, bz23, 2, 3, 2, 3));

    const v128_t sum = wasm_f64x2_add(wasm_f64x2_add(wasm_f64x2_add(n0, n1), n2), n3);
    return wasm_f64x2_mul(wasm_f64x2_splat(32.696434), sum);
}

v128_t SimplexNoise::Noise3DFBM2vVec(v128_t vx, v128_t vy, v128_t vz,
                                     int nOctaves, double deltaAmp,
                                     double deltaWLen) const {
    return Noise3DFBMInitialAmp2vVec(vx, vy, vz, nOctaves, deltaAmp, deltaWLen,
                                     0.5);
}

v128_t SimplexNoise::Noise3DFBMInitialAmp2vVec(v128_t vx, v128_t vy, v128_t vz,
                                               int nOctaves, double deltaAmp,
                                               double deltaWLen,
                                               double initialAmp) const {
    v128_t sum = wasm_f64x2_splat(0.0);
    double amp = initialAmp;
    const v128_t vWLen = wasm_f64x2_splat(deltaWLen);
    for (int i = 0; i < nOctaves; ++i) {
        const v128_t sample = Noise2xVec(vx, vy, vz);
        sum = wasm_f64x2_add(sum, wasm_f64x2_mul(sample, wasm_f64x2_splat(amp)));
        amp *= deltaAmp;
        vx = wasm_f64x2_mul(vx, vWLen);
        vy = wasm_f64x2_mul(vy, vWLen);
        vz = wasm_f64x2_mul(vz, vWLen);
    }
    return sum;
}

void SimplexNoise::RidgedAndFBM3D2vVec(v128_t vx, v128_t vy, v128_t vz,
                                       int nOctaves, double ridgedDeltaAmp,
                                       double ridgedInitialAmp,
                                       double fbmDeltaAmp, double fbmInitialAmp,
                                       double deltaWLen, v128_t &outRidged,
                                       v128_t &outFbm) const {
    v128_t ridged = wasm_f64x2_splat(0.0);
    v128_t fbm = wasm_f64x2_splat(0.0);
    double ridgedAmp = ridgedInitialAmp;
    double fbmAmp = fbmInitialAmp;
    const v128_t vWLen = wasm_f64x2_splat(deltaWLen);
    for (int i = 0; i < nOctaves; ++i) {
        const v128_t sample = Noise2xVec(vx, vy, vz);
        ridged = wasm_f64x2_add(
            ridged,
            wasm_f64x2_abs(wasm_f64x2_mul(sample, wasm_f64x2_splat(ridgedAmp))));
        fbm = wasm_f64x2_add(fbm, wasm_f64x2_mul(sample, wasm_f64x2_splat(fbmAmp)));
        ridgedAmp *= ridgedDeltaAmp;
        fbmAmp *= fbmDeltaAmp;
        vx = wasm_f64x2_mul(vx, vWLen);
        vy = wasm_f64x2_mul(vy, vWLen);
        vz = wasm_f64x2_mul(vz, vWLen);
    }
    outRidged = ridged;
    outFbm = fbm;
}
#endif

void SimplexNoise::Noise4x(const double x[4], const double y[4],
                           const double z[4], double out[4]) const {
#if defined(DSP_HAS_AVX2)
    const __m256d res = Noise4xVec(_mm256_loadu_pd(x), _mm256_loadu_pd(y),
                                   _mm256_loadu_pd(z));
    _mm256_storeu_pd(out, res);
#elif defined(DSP_HAS_WASM_SIMD)
    wasm_v128_store(out, Noise2xVec(wasm_v128_load(x), wasm_v128_load(y),
                                    wasm_v128_load(z)));
    wasm_v128_store(out + 2, Noise2xVec(wasm_v128_load(x + 2), wasm_v128_load(y + 2),
                                        wasm_v128_load(z + 2)));
#else
    Noise2x(x[0], y[0], z[0], x[1], y[1], z[1], out[0], out[1]);
    Noise2x(x[2], y[2], z[2], x[3], y[3], z[3], out[2], out[3]);
#endif
}

void SimplexNoise::Noise2x(double x0, double y0, double z0,
                           double x1, double y1, double z1,
                           double &out0, double &out1) const {
#if defined(DSP_HAS_WASM_SIMD)
    const v128_t res = Noise2xVec(wasm_f64x2_make(x0, x1),
                                  wasm_f64x2_make(y0, y1),
                                  wasm_f64x2_make(z0, z1));
    out0 = wasm_f64x2_extract_lane(res, 0);
    out1 = wasm_f64x2_extract_lane(res, 1);
#elif defined(DSP_HAS_SSE2)
    const __m128d vx = _mm_set_pd(x1, x0);
    const __m128d vy = _mm_set_pd(y1, y0);
    const __m128d vz = _mm_set_pd(z1, z0);

    const __m128d vF3 = _mm_set1_pd(F3);
    const __m128d vG3 = _mm_set1_pd(G3);
    const __m128d vG3_2 = _mm_set1_pd(G3_2);
    const __m128d vG3_3 = _mm_set1_pd(G3_3);
    const __m128d vOne = _mm_set1_pd(1.0);
    const __m128d vZero = _mm_setzero_pd();
    const __m128d v06 = _mm_set1_pd(0.6);

    const __m128d vs = _mm_mul_pd(_mm_add_pd(_mm_add_pd(vx, vy), vz), vF3);

#if defined(DSP_HAS_AVX2)
    const __m128d di = _mm_floor_pd(_mm_add_pd(vx, vs));
    const __m128d dj = _mm_floor_pd(_mm_add_pd(vy, vs));
    const __m128d dk = _mm_floor_pd(_mm_add_pd(vz, vs));
    const __m128i vi = _mm_cvttpd_epi32(di);
    const __m128i vj = _mm_cvttpd_epi32(dj);
    const __m128i vk = _mm_cvttpd_epi32(dk);
#else
    auto floor2 = [&](__m128d v, __m128i &outInt, __m128d &outDbl) {
        const __m128i ti = _mm_cvttpd_epi32(v);
        const __m128d td = _mm_cvtepi32_pd(ti);
        const __m128d lt = _mm_cmplt_pd(v, td);
        const __m128i adj =
            _mm_shuffle_epi32(_mm_castpd_si128(lt), _MM_SHUFFLE(3, 1, 2, 0));
        outInt = _mm_add_epi32(ti, adj);
        outDbl = _mm_sub_pd(td, _mm_and_pd(lt, vOne));
    };

    __m128i vi, vj, vk;
    __m128d di, dj, dk;
    floor2(_mm_add_pd(vx, vs), vi, di);
    floor2(_mm_add_pd(vy, vs), vj, dj);
    floor2(_mm_add_pd(vz, vs), vk, dk);
#endif

    const __m128i vijk = _mm_add_epi32(_mm_add_epi32(vi, vj), vk);
    const __m128d vt = _mm_mul_pd(_mm_cvtepi32_pd(vijk), vG3);

    const __m128d rx0 = _mm_sub_pd(vx, _mm_sub_pd(di, vt));
    const __m128d ry0 = _mm_sub_pd(vy, _mm_sub_pd(dj, vt));
    const __m128d rz0 = _mm_sub_pd(vz, _mm_sub_pd(dk, vt));

    const __m128d mxy = _mm_cmpge_pd(rx0, ry0);
    const __m128d myz = _mm_cmpge_pd(ry0, rz0);
    const __m128d mxz = _mm_cmpge_pd(rx0, rz0);

    const __m128d di1 = _mm_and_pd(_mm_and_pd(mxy, mxz), vOne);
    const __m128d dj1 = _mm_and_pd(_mm_andnot_pd(mxy, myz), vOne);
    const __m128d dk1 = _mm_andnot_pd(_mm_or_pd(mxz, myz), vOne);
    const __m128d di2 = _mm_and_pd(_mm_or_pd(mxy, mxz), vOne);
    const __m128d dj2 = _mm_andnot_pd(_mm_andnot_pd(myz, mxy), vOne);
    const __m128d dk2 = _mm_andnot_pd(_mm_and_pd(mxz, myz), vOne);

    const __m128d rx1 = _mm_add_pd(_mm_sub_pd(rx0, di1), vG3);
    const __m128d ry1 = _mm_add_pd(_mm_sub_pd(ry0, dj1), vG3);
    const __m128d rz1 = _mm_add_pd(_mm_sub_pd(rz0, dk1), vG3);

    const __m128d rx2 = _mm_add_pd(_mm_sub_pd(rx0, di2), vG3_2);
    const __m128d ry2 = _mm_add_pd(_mm_sub_pd(ry0, dj2), vG3_2);
    const __m128d rz2 = _mm_add_pd(_mm_sub_pd(rz0, dk2), vG3_2);

    const __m128d rx3 = _mm_add_pd(_mm_sub_pd(rx0, vOne), vG3_3);
    const __m128d ry3 = _mm_add_pd(_mm_sub_pd(ry0, vOne), vG3_3);
    const __m128d rz3 = _mm_add_pd(_mm_sub_pd(rz0, vOne), vG3_3);

    const int xy = _mm_movemask_pd(mxy);
    const int yz = _mm_movemask_pd(myz);
    const int xz = _mm_movemask_pd(mxz);
    const int i1b = xy & xz;
    const int j1b = (~xy) & yz;
    const int k1b = (~xz) & (~yz);
    const int i2b = xy | xz;
    const int j2b = (~xy) | yz;
    const int k2b = (~xz) | (~yz);

    const int ia0 = _mm_cvtsi128_si32(vi) & 0xff;
    const int ia1 = _mm_cvtsi128_si32(_mm_srli_si128(vi, 4)) & 0xff;
    const int ja0 = _mm_cvtsi128_si32(vj) & 0xff;
    const int ja1 = _mm_cvtsi128_si32(_mm_srli_si128(vj, 4)) & 0xff;
    const int ka0 = _mm_cvtsi128_si32(vk) & 0xff;
    const int ka1 = _mm_cvtsi128_si32(_mm_srli_si128(vk, 4)) & 0xff;

    const auto *pTab = perm.data();
    const auto *pMod = permMod12.data();
    const int pk0_0 = pTab[ka0];
    const int pk0_1 = pTab[ka0 + 1];
    const int pk1_0 = pTab[ka1];
    const int pk1_1 = pTab[ka1 + 1];
    const int g0_0 = pMod[ia0 + pTab[ja0 + pk0_0]];
    const int g0_1 = pMod[ia1 + pTab[ja1 + pk1_0]];
    const int g1_0 = pMod[ia0 + (i1b & 1) + pTab[ja0 + (j1b & 1) + ((k1b & 1) ? pk0_1 : pk0_0)]];
    const int g1_1 = pMod[ia1 + ((i1b >> 1) & 1) + pTab[ja1 + ((j1b >> 1) & 1) + (((k1b >> 1) & 1) ? pk1_1 : pk1_0)]];
    const int g2_0 = pMod[ia0 + (i2b & 1) + pTab[ja0 + (j2b & 1) + ((k2b & 1) ? pk0_1 : pk0_0)]];
    const int g2_1 = pMod[ia1 + ((i2b >> 1) & 1) + pTab[ja1 + ((j2b >> 1) & 1) + (((k2b >> 1) & 1) ? pk1_1 : pk1_0)]];
    const int g3_0 = pMod[ia0 + 1 + pTab[ja0 + 1 + pk0_1]];
    const int g3_1 = pMod[ia1 + 1 + pTab[ja1 + 1 + pk1_1]];

#if defined(DSP_HAS_AVX2)
    const std::uint32_t g01 =
        static_cast<std::uint32_t>(g0_0) |
        (static_cast<std::uint32_t>(g0_1) << 8) |
        (static_cast<std::uint32_t>(g1_0) << 16) |
        (static_cast<std::uint32_t>(g1_1) << 24);
    const std::uint32_t g23 =
        static_cast<std::uint32_t>(g2_0) |
        (static_cast<std::uint32_t>(g2_1) << 8) |
        (static_cast<std::uint32_t>(g3_0) << 16) |
        (static_cast<std::uint32_t>(g3_1) << 24);
    const __m128i vgAll = _mm_setr_epi32(
        static_cast<int>(g01), static_cast<int>(g23), 0, 0);
    const __m128i kGradX8 = _mm_setr_epi8(
        1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 0, 0, 0, 0);
    const __m128i kGradY8 = _mm_setr_epi8(
        1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 0, 0, 0, 0);
    const __m128i kGradZ8 = _mm_setr_epi8(
        0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 0, 0, 0);
    const __m128i bxAll = _mm_shuffle_epi8(kGradX8, vgAll);
    const __m128i byAll = _mm_shuffle_epi8(kGradY8, vgAll);
    const __m128i bzAll = _mm_shuffle_epi8(kGradZ8, vgAll);

    auto corner = [&](__m128d rx, __m128d ry, __m128d rz,
                      __m128i bx, __m128i by, __m128i bz) {
        const __m128d t = _mm_sub_pd(
            _mm_sub_pd(_mm_sub_pd(v06, _mm_mul_pd(rx, rx)), _mm_mul_pd(ry, ry)),
            _mm_mul_pd(rz, rz));
        const __m128d tsq = _mm_mul_pd(t, t);
        const __m128d t4 = _mm_mul_pd(tsq, tsq);
        const __m128d gx = _mm_cvtepi32_pd(_mm_cvtepi8_epi32(bx));
        const __m128d gy = _mm_cvtepi32_pd(_mm_cvtepi8_epi32(by));
        const __m128d gz = _mm_cvtepi32_pd(_mm_cvtepi8_epi32(bz));
        const __m128d dp = _mm_add_pd(
            _mm_add_pd(_mm_mul_pd(gx, rx), _mm_mul_pd(gy, ry)),
            _mm_mul_pd(gz, rz));
        const __m128d mask = _mm_cmplt_pd(t, vZero);
        return _mm_andnot_pd(mask, _mm_mul_pd(t4, dp));
    };

    const __m128d n0 = corner(rx0, ry0, rz0, bxAll, byAll, bzAll);
    const __m128d n1 = corner(rx1, ry1, rz1,
                              _mm_srli_si128(bxAll, 2),
                              _mm_srli_si128(byAll, 2),
                              _mm_srli_si128(bzAll, 2));
    const __m128d n2 = corner(rx2, ry2, rz2,
                              _mm_srli_si128(bxAll, 4),
                              _mm_srli_si128(byAll, 4),
                              _mm_srli_si128(bzAll, 4));
    const __m128d n3 = corner(rx3, ry3, rz3,
                              _mm_srli_si128(bxAll, 6),
                              _mm_srli_si128(byAll, 6),
                              _mm_srli_si128(bzAll, 6));
#else
    static constexpr std::array<double, 12> kGrad3X = {
        1.0, -1.0, 1.0, -1.0, 1.0, -1.0, 1.0, -1.0, 0.0, 0.0, 0.0, 0.0
    };
    static constexpr std::array<double, 12> kGrad3Y = {
        1.0, 1.0, -1.0, -1.0, 0.0, 0.0, 0.0, 0.0, 1.0, -1.0, 1.0, -1.0
    };
    static constexpr std::array<double, 12> kGrad3Z = {
        0.0, 0.0, 0.0, 0.0, 1.0, 1.0, -1.0, -1.0, 1.0, 1.0, -1.0, -1.0
    };

    auto corner = [&](__m128d rx, __m128d ry, __m128d rz, int g0, int g1) {
        const __m128d t = _mm_sub_pd(
            _mm_sub_pd(_mm_sub_pd(v06, _mm_mul_pd(rx, rx)), _mm_mul_pd(ry, ry)),
            _mm_mul_pd(rz, rz));
        const __m128d tsq = _mm_mul_pd(t, t);
        const __m128d t4 = _mm_mul_pd(tsq, tsq);
        const __m128d gx = _mm_set_pd(kGrad3X[g1], kGrad3X[g0]);
        const __m128d gy = _mm_set_pd(kGrad3Y[g1], kGrad3Y[g0]);
        const __m128d gz = _mm_set_pd(kGrad3Z[g1], kGrad3Z[g0]);
        const __m128d dp = _mm_add_pd(
            _mm_add_pd(_mm_mul_pd(gx, rx), _mm_mul_pd(gy, ry)),
            _mm_mul_pd(gz, rz));
        const __m128d mask = _mm_cmplt_pd(t, vZero);
        return _mm_andnot_pd(mask, _mm_mul_pd(t4, dp));
    };

    const __m128d n0 = corner(rx0, ry0, rz0, g0_0, g0_1);
    const __m128d n1 = corner(rx1, ry1, rz1, g1_0, g1_1);
    const __m128d n2 = corner(rx2, ry2, rz2, g2_0, g2_1);
    const __m128d n3 = corner(rx3, ry3, rz3, g3_0, g3_1);
#endif

    const __m128d sum = _mm_add_pd(_mm_add_pd(_mm_add_pd(n0, n1), n2), n3);
    const __m128d res = _mm_mul_pd(_mm_set1_pd(32.696434), sum);
    out0 = _mm_cvtsd_f64(res);
    out1 = _mm_cvtsd_f64(_mm_unpackhi_pd(res, res));
#else
    out0 = Noise(x0, y0, z0);
    out1 = Noise(x1, y1, z1);
#endif
}

double SimplexNoise::Noise(double x, double y, double z, double w) const {
    double num = (x + y + z + w) * F4;
    int num2 = fastFloor(x + num);
    int num3 = fastFloor(y + num);
    int num4 = fastFloor(z + num);
    int num5 = fastFloor(w + num);
    double num6 = static_cast<double>(num2 + num3 + num4 + num5) * G4;
    double num7 = static_cast<double>(num2) - num6;
    double num8 = static_cast<double>(num3) - num6;
    double num9 = static_cast<double>(num4) - num6;
    double num10 = static_cast<double>(num5) - num6;
    double num11 = x - num7;
    double num12 = y - num8;
    double num13 = z - num9;
    double num14 = w - num10;
    int num15 = 0;
    int num16 = 0;
    int num17 = 0;
    int num18 = 0;
    if (num11 > num12) ++num15; else ++num16;
    if (num11 > num13) ++num15; else ++num17;
    if (num11 > num14) ++num15; else ++num18;
    if (num12 > num13) ++num16; else ++num17;
    if (num12 > num14) ++num16; else ++num18;
    if (num13 > num14) ++num17; else ++num18;
    int num19 = (num15 >= 3) ? 1 : 0;
    int num20 = (num16 >= 3) ? 1 : 0;
    int num21 = (num17 >= 3) ? 1 : 0;
    int num22 = (num18 >= 3) ? 1 : 0;
    int num23 = (num15 >= 2) ? 1 : 0;
    int num24 = (num16 >= 2) ? 1 : 0;
    int num25 = (num17 >= 2) ? 1 : 0;
    int num26 = (num18 >= 2) ? 1 : 0;
    int num27 = (num15 >= 1) ? 1 : 0;
    int num28 = (num16 >= 1) ? 1 : 0;
    int num29 = (num17 >= 1) ? 1 : 0;
    int num30 = (num18 >= 1) ? 1 : 0;
    double num31 = num11 - static_cast<double>(num19) + G4;
    double num32 = num12 - static_cast<double>(num20) + G4;
    double num33 = num13 - static_cast<double>(num21) + G4;
    double num34 = num14 - static_cast<double>(num22) + G4;
    double num35 = num11 - static_cast<double>(num23) + 2.0 * G4;
    double num36 = num12 - static_cast<double>(num24) + 2.0 * G4;
    double num37 = num13 - static_cast<double>(num25) + 2.0 * G4;
    double num38 = num14 - static_cast<double>(num26) + 2.0 * G4;
    double num39 = num11 - static_cast<double>(num27) + 3.0 * G4;
    double num40 = num12 - static_cast<double>(num28) + 3.0 * G4;
    double num41 = num13 - static_cast<double>(num29) + 3.0 * G4;
    double num42 = num14 - static_cast<double>(num30) + 3.0 * G4;
    double num43 = num11 - 1.0 + 4.0 * G4;
    double num44 = num12 - 1.0 + 4.0 * G4;
    double num45 = num13 - 1.0 + 4.0 * G4;
    double num46 = num14 - 1.0 + 4.0 * G4;
    int num47 = num2 & 0xff;
    int num48 = num3 & 0xff;
    int num49 = num4 & 0xff;
    int num50 = num5 & 0xff;
    int num51 = perm[num47 + perm[num48 + perm[num49 + perm[num50]]]] % 32;
    int num52 = perm[num47 + num19 + perm[num48 + num20 + perm[num49 + num21 + perm[num50 + num22]]]] % 32;
    int num53 = perm[num47 + num23 + perm[num48 + num24 + perm[num49 + num25 + perm[num50 + num26]]]] % 32;
    int num54 = perm[num47 + num27 + perm[num48 + num28 + perm[num49 + num29 + perm[num50 + num30]]]] % 32;
    int num55 = perm[num47 + 1 + perm[num48 + 1 + perm[num49 + 1 + perm[num50 + 1]]]] % 32;
    double num56 = 0.6 - num11 * num11 - num12 * num12 - num13 * num13 - num14 * num14;
    double num57;
    if (num56 < 0.0) num57 = 0.0;
    else { num56 *= num56; num57 = num56 * num56 * dot(grad4[static_cast<std::size_t>(num51)], num11, num12, num13, num14); }
    double num58 = 0.6 - num31 * num31 - num32 * num32 - num33 * num33 - num34 * num34;
    double num59;
    if (num58 < 0.0) num59 = 0.0;
    else { num58 *= num58; num59 = num58 * num58 * dot(grad4[static_cast<std::size_t>(num52)], num31, num32, num33, num34); }
    double num60 = 0.6 - num35 * num35 - num36 * num36 - num37 * num37 - num38 * num38;
    double num61;
    if (num60 < 0.0) num61 = 0.0;
    else { num60 *= num60; num61 = num60 * num60 * dot(grad4[static_cast<std::size_t>(num53)], num35, num36, num37, num38); }
    double num62 = 0.6 - num39 * num39 - num40 * num40 - num41 * num41 - num42 * num42;
    double num63;
    if (num62 < 0.0) num63 = 0.0;
    else { num62 *= num62; num63 = num62 * num62 * dot(grad4[static_cast<std::size_t>(num54)], num39, num40, num41, num42); }
    double num64 = 0.6 - num43 * num43 - num44 * num44 - num45 * num45 - num46 * num46;
    double num65;
    if (num64 < 0.0) num65 = 0.0;
    else { num64 *= num64; num65 = num64 * num64 * dot(grad4[static_cast<std::size_t>(num55)], num43, num44, num45, num46); }
    return 27.29 * (num57 + num59 + num61 + num63 + num65);
}

double SimplexNoise::Noise2DFBM(double x, double y, int nOctaves,
                                double deltaAmp, double deltaWLen) const {
    double num = 0.0;
    double num2 = 0.5;
    for (int i = 0; i < nOctaves; ++i) {
        num += Noise(x, y) * num2;
        num2 *= deltaAmp;
        x *= deltaWLen;
        y *= deltaWLen;
    }
    return num;
}

double SimplexNoise::Noise3DFBM(double x, double y, double z, int nOctaves,
                                double deltaAmp, double deltaWLen) const {
    return Noise3DFBMInitialAmp(x, y, z, nOctaves, deltaAmp, deltaWLen, 0.5);
}

double SimplexNoise::Noise3DFBMInitialAmp(double x, double y, double z,
                                          int nOctaves, double deltaAmp,
                                          double deltaWLen, double initialAmp) const {
    double num = 0.0;
    double num2 = initialAmp;
    int i = 0;
#if defined(DSP_HAS_AVX2)
    for (; i + 3 < nOctaves; i += 4) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        const double x2 = x1 * deltaWLen;
        const double y2 = y1 * deltaWLen;
        const double z2 = z1 * deltaWLen;
        const double x3 = x2 * deltaWLen;
        const double y3 = y2 * deltaWLen;
        const double z3 = z2 * deltaWLen;
        alignas(32) double s[4];
        _mm256_store_pd(
            s, Noise4xVec(_mm256_setr_pd(x, x1, x2, x3),
                          _mm256_setr_pd(y, y1, y2, y3),
                          _mm256_setr_pd(z, z1, z2, z3)));
        num += s[0] * num2;
        num2 *= deltaAmp;
        num += s[1] * num2;
        num2 *= deltaAmp;
        num += s[2] * num2;
        num2 *= deltaAmp;
        num += s[3] * num2;
        num2 *= deltaAmp;
        x = x3 * deltaWLen;
        y = y3 * deltaWLen;
        z = z3 * deltaWLen;
    }
#endif
    for (; i + 1 < nOctaves; i += 2) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        double s0, s1;
        Noise2x(x, y, z, x1, y1, z1, s0, s1);
        num += s0 * num2;
        num2 *= deltaAmp;
        num += s1 * num2;
        num2 *= deltaAmp;
        x = x1 * deltaWLen;
        y = y1 * deltaWLen;
        z = z1 * deltaWLen;
    }
    if (i < nOctaves) {
        num += Noise(x, y, z) * num2;
    }
    return num;
}

double SimplexNoise::RidgedNoise(double x, double y, double z, int nOctaves,
                                 double deltaAmp, double deltaWLen,
                                 double initialAmp) const {
    double num = 0.0;
    double num2 = initialAmp;
    int i = 0;
#if defined(DSP_HAS_AVX2)
    for (; i + 3 < nOctaves; i += 4) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        const double x2 = x1 * deltaWLen;
        const double y2 = y1 * deltaWLen;
        const double z2 = z1 * deltaWLen;
        const double x3 = x2 * deltaWLen;
        const double y3 = y2 * deltaWLen;
        const double z3 = z2 * deltaWLen;
        alignas(32) double s[4];
        _mm256_store_pd(
            s, Noise4xVec(_mm256_setr_pd(x, x1, x2, x3),
                          _mm256_setr_pd(y, y1, y2, y3),
                          _mm256_setr_pd(z, z1, z2, z3)));
        num += std::abs(s[0] * num2);
        num2 *= deltaAmp;
        num += std::abs(s[1] * num2);
        num2 *= deltaAmp;
        num += std::abs(s[2] * num2);
        num2 *= deltaAmp;
        num += std::abs(s[3] * num2);
        num2 *= deltaAmp;
        x = x3 * deltaWLen;
        y = y3 * deltaWLen;
        z = z3 * deltaWLen;
    }
#endif
    for (; i + 1 < nOctaves; i += 2) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        double s0, s1;
        Noise2x(x, y, z, x1, y1, z1, s0, s1);
        num += std::abs(s0 * num2);
        num2 *= deltaAmp;
        num += std::abs(s1 * num2);
        num2 *= deltaAmp;
        x = x1 * deltaWLen;
        y = y1 * deltaWLen;
        z = z1 * deltaWLen;
    }
    if (i < nOctaves) {
        num += std::abs(Noise(x, y, z) * num2);
    }
    return num;
}

std::pair<double, double> SimplexNoise::RidgedAndFBM3D(
    double x, double y, double z, int nOctaves,
    double ridgedDeltaAmp, double ridgedInitialAmp,
    double fbmDeltaAmp, double fbmInitialAmp,
    double deltaWLen) const {
    double ridged = 0.0;
    double fbm = 0.0;
    double ridgedAmp = ridgedInitialAmp;
    double fbmAmp = fbmInitialAmp;
    int i = 0;
#if defined(DSP_HAS_AVX2)
    for (; i + 3 < nOctaves; i += 4) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        const double x2 = x1 * deltaWLen;
        const double y2 = y1 * deltaWLen;
        const double z2 = z1 * deltaWLen;
        const double x3 = x2 * deltaWLen;
        const double y3 = y2 * deltaWLen;
        const double z3 = z2 * deltaWLen;
        alignas(32) double s[4];
        _mm256_store_pd(
            s, Noise4xVec(_mm256_setr_pd(x, x1, x2, x3),
                          _mm256_setr_pd(y, y1, y2, y3),
                          _mm256_setr_pd(z, z1, z2, z3)));
        for (int k = 0; k < 4; ++k) {
            ridged += std::abs(s[k] * ridgedAmp);
            fbm += s[k] * fbmAmp;
            ridgedAmp *= ridgedDeltaAmp;
            fbmAmp *= fbmDeltaAmp;
        }
        x = x3 * deltaWLen;
        y = y3 * deltaWLen;
        z = z3 * deltaWLen;
    }
#endif
    for (; i + 1 < nOctaves; i += 2) {
        const double x1 = x * deltaWLen;
        const double y1 = y * deltaWLen;
        const double z1 = z * deltaWLen;
        double s0, s1;
        Noise2x(x, y, z, x1, y1, z1, s0, s1);
        ridged += std::abs(s0 * ridgedAmp);
        fbm += s0 * fbmAmp;
        ridgedAmp *= ridgedDeltaAmp;
        fbmAmp *= fbmDeltaAmp;
        ridged += std::abs(s1 * ridgedAmp);
        fbm += s1 * fbmAmp;
        ridgedAmp *= ridgedDeltaAmp;
        fbmAmp *= fbmDeltaAmp;
        x = x1 * deltaWLen;
        y = y1 * deltaWLen;
        z = z1 * deltaWLen;
    }
    if (i < nOctaves) {
        const double sample = Noise(x, y, z);
        ridged += std::abs(sample * ridgedAmp);
        fbm += sample * fbmAmp;
    }
    return {ridged, fbm};
}

}
