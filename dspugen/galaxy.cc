/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#include "galaxy.hh"

#include "settings.hh"
#include "util/dotnet35random.hh"
#include "util/mempool.hh"
#include "util/instrumentation.hh"
#include "vectors.hh"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#define DSP_HAS_AVX2 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define DSP_HAS_WASM_SIMD 1
#endif
#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace dspugen {

Settings settings;

static thread_local util::MemPool<Galaxy> *gpool;

constexpr double MIN_DIST = 2.0;
constexpr double MIN_STEP = 2.0;
constexpr double MAX_STEP = 3.2;
constexpr double FLATTEN = 0.18;

// Upper bound on the points one walk can accept, independent of maxCount: one origin,
// at most 7 first-stage points (num4 = int(r * 2 + 6) with r in [0, 1)), then at most
// 256 rounds that each move every drunk point at most once. 1 + 7 + 256 * 7 = 1800.
constexpr std::size_t MAX_WALK_POINTS = 2048;

// Contiguous 32-byte-aligned SoA float32 mirror of accepted star positions
// alongside exact double VectorLF3 coordinates. Scanning 8 stars per AVX2
// vector (or 4 per WASM SIMD128 vector) with a conservative float32
// squared-distance prefilter and exact double verification beats open-addressed
// spatial hashing by >2x at typical galaxy sizes (32-256 stars) with zero grid
// setup or pointer chasing. Sixteen trailing sentinel slots (fx = 1e10f) allow
// aligned full-width vector loads with no scalar tail loop.
struct PositionScratch {
    std::vector<VectorLF3> poses;
    std::vector<VectorLF3> drunk;
    alignas(32) float fx[MAX_WALK_POINTS + 16] = {};
    alignas(32) float fy[MAX_WALK_POINTS + 16] = {};
    alignas(32) float fz[MAX_WALK_POINTS + 16] = {};
};

static thread_local PositionScratch positionScratch;

void Galaxy::initThread() {
    gpool = new util::MemPool<Galaxy>();
}

void Galaxy::releaseThread() {
    delete gpool;
}

static inline void PushPose(PositionScratch &scratch, const VectorLF3 &pt) {
    const std::size_t n = scratch.poses.size();
    scratch.poses.emplace_back(pt);
    scratch.fx[n] = static_cast<float>(pt.x);
    scratch.fy[n] = static_cast<float>(pt.y);
    scratch.fz[n] = static_cast<float>(pt.z);
    // Maintain 16 trailing finite sentinel lanes beyond poses.size() so full
    // 16-wide SIMD blocks never trigger false hits or out-of-bounds reads.
    scratch.fx[n + 16] = 1e10f;
}

static inline unsigned ctz32(unsigned mask) {
#if defined(_MSC_VER)
    unsigned long idx = 0;
    _BitScanForward(&idx, mask);
    return static_cast<unsigned>(idx);
#else
    return static_cast<unsigned>(__builtin_ctz(mask));
#endif
}

static inline bool VerifyExactCollision(const VectorLF3 &pt,
                                        const VectorLF3 &pt2,
                                        double sqrDist) {
    const double dx = pt.x - pt2.x;
    const double dy = pt.y - pt2.y;
    const double dz = pt.z - pt2.z;
    return dx * dx + dy * dy + dz * dz < sqrDist;
}

// Existential collision test: returns true iff any accepted point lies strictly
// closer than minDist in exact double-precision Euclidean distance.
static bool CheckCollision(const VectorLF3 &pt, double minDist,
                           const PositionScratch &scratch) {
    const double sqrDist = minDist * minDist;
    const std::size_t count = scratch.poses.size();
    const VectorLF3 *ptsData = scratch.poses.data();

    // Coordinates are bounded by MAX_STEP * 257 < 823, where float32 ULP is
    // <= 6.1e-5 and float32 squared-distance error near d=2 is < 2e-3. Adding
    // 0.01f guarantees zero false negatives while rejecting >99.9% of non-hits.
    // Padding lanes [count .. count+15] have fx = 1e10f and finite fy/fz, so
    // d >= 1e20f > vBound and their compare bits are always 0.
#if defined(DSP_HAS_AVX2)
    const float *px = scratch.fx;
    const float *py = scratch.fy;
    const float *pz = scratch.fz;
    const __m256 vx = _mm256_set1_ps(static_cast<float>(pt.x));
    const __m256 vy = _mm256_set1_ps(static_cast<float>(pt.y));
    const __m256 vz = _mm256_set1_ps(static_cast<float>(pt.z));
    const __m256 vBound = _mm256_set1_ps(static_cast<float>(sqrDist) + 0.01f);
    auto checkMask8 = [&](std::size_t base, unsigned mask) -> bool {
        while (mask != 0) {
            const unsigned bit = ctz32(mask);
            mask &= mask - 1;
            DSP_INSTRUMENT(++util::instrumentation::local().collisionComparisons);
            if (VerifyExactCollision(pt, ptsData[base + bit], sqrDist)) {
                DSP_INSTRUMENT(++util::instrumentation::local().collisionRejects);
                return true;
            }
        }
        return false;
    };
    // Scan in reverse (newest points first): drunk-walk candidates most often
    // collide with recently placed neighbors, allowing earlier exits.
    std::size_t rem = count;
    if (rem & 15) {
        const std::size_t tailBase = rem & ~static_cast<std::size_t>(15);
        if ((rem - tailBase) <= 8) {
            const __m256 dx = _mm256_sub_ps(vx, _mm256_load_ps(px + tailBase));
            const __m256 dy = _mm256_sub_ps(vy, _mm256_load_ps(py + tailBase));
            const __m256 dz = _mm256_sub_ps(vz, _mm256_load_ps(pz + tailBase));
            const __m256 d = _mm256_add_ps(
                _mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)),
                _mm256_mul_ps(dz, dz));
            const unsigned m = static_cast<unsigned>(
                _mm256_movemask_ps(_mm256_cmp_ps(d, vBound, _CMP_LT_OQ)));
            if (m != 0 && checkMask8(tailBase, m)) return true;
        } else {
            const __m256 dx0 = _mm256_sub_ps(vx, _mm256_load_ps(px + tailBase));
            const __m256 dy0 = _mm256_sub_ps(vy, _mm256_load_ps(py + tailBase));
            const __m256 dz0 = _mm256_sub_ps(vz, _mm256_load_ps(pz + tailBase));
            const __m256 d0 = _mm256_add_ps(
                _mm256_add_ps(_mm256_mul_ps(dx0, dx0), _mm256_mul_ps(dy0, dy0)),
                _mm256_mul_ps(dz0, dz0));
            const __m256 dx1 = _mm256_sub_ps(vx, _mm256_load_ps(px + tailBase + 8));
            const __m256 dy1 = _mm256_sub_ps(vy, _mm256_load_ps(py + tailBase + 8));
            const __m256 dz1 = _mm256_sub_ps(vz, _mm256_load_ps(pz + tailBase + 8));
            const __m256 d1 = _mm256_add_ps(
                _mm256_add_ps(_mm256_mul_ps(dx1, dx1), _mm256_mul_ps(dy1, dy1)),
                _mm256_mul_ps(dz1, dz1));
            const unsigned m0 = static_cast<unsigned>(
                _mm256_movemask_ps(_mm256_cmp_ps(d0, vBound, _CMP_LT_OQ)));
            const unsigned m1 = static_cast<unsigned>(
                _mm256_movemask_ps(_mm256_cmp_ps(d1, vBound, _CMP_LT_OQ)));
            if ((m0 | m1) != 0) {
                if (checkMask8(tailBase + 8, m1) || checkMask8(tailBase, m0)) return true;
            }
        }
        rem = tailBase;
    }
    while (rem >= 16) {
        rem -= 16;
        const __m256 dx0 = _mm256_sub_ps(vx, _mm256_load_ps(px + rem));
        const __m256 dy0 = _mm256_sub_ps(vy, _mm256_load_ps(py + rem));
        const __m256 dz0 = _mm256_sub_ps(vz, _mm256_load_ps(pz + rem));
        const __m256 d0 = _mm256_add_ps(
            _mm256_add_ps(_mm256_mul_ps(dx0, dx0), _mm256_mul_ps(dy0, dy0)),
            _mm256_mul_ps(dz0, dz0));
        const __m256 dx1 = _mm256_sub_ps(vx, _mm256_load_ps(px + rem + 8));
        const __m256 dy1 = _mm256_sub_ps(vy, _mm256_load_ps(py + rem + 8));
        const __m256 dz1 = _mm256_sub_ps(vz, _mm256_load_ps(pz + rem + 8));
        const __m256 d1 = _mm256_add_ps(
            _mm256_add_ps(_mm256_mul_ps(dx1, dx1), _mm256_mul_ps(dy1, dy1)),
            _mm256_mul_ps(dz1, dz1));
        const unsigned m0 = static_cast<unsigned>(
            _mm256_movemask_ps(_mm256_cmp_ps(d0, vBound, _CMP_LT_OQ)));
        const unsigned m1 = static_cast<unsigned>(
            _mm256_movemask_ps(_mm256_cmp_ps(d1, vBound, _CMP_LT_OQ)));
        if ((m0 | m1) != 0) {
            if (checkMask8(rem + 8, m1) || checkMask8(rem, m0)) return true;
        }
    }
    return false;
#elif defined(DSP_HAS_WASM_SIMD)
    const float *px = scratch.fx;
    const float *py = scratch.fy;
    const float *pz = scratch.fz;
    const v128_t vx = wasm_f32x4_splat(static_cast<float>(pt.x));
    const v128_t vy = wasm_f32x4_splat(static_cast<float>(pt.y));
    const v128_t vz = wasm_f32x4_splat(static_cast<float>(pt.z));
    const v128_t vBound = wasm_f32x4_splat(static_cast<float>(sqrDist) + 0.01f);
    auto checkMask4 = [&](std::size_t base, unsigned mask) -> bool {
        while (mask != 0) {
            const unsigned bit = ctz32(mask);
            mask &= mask - 1;
            DSP_INSTRUMENT(++util::instrumentation::local().collisionComparisons);
            if (VerifyExactCollision(pt, ptsData[base + bit], sqrDist)) {
                DSP_INSTRUMENT(++util::instrumentation::local().collisionRejects);
                return true;
            }
        }
        return false;
    };
    std::size_t rem = count;
    if (rem & 7) {
        const std::size_t tailBase = rem & ~static_cast<std::size_t>(7);
        if ((rem - tailBase) <= 4) {
            const v128_t dx = wasm_f32x4_sub(vx, wasm_v128_load(px + tailBase));
            const v128_t dy = wasm_f32x4_sub(vy, wasm_v128_load(py + tailBase));
            const v128_t dz = wasm_f32x4_sub(vz, wasm_v128_load(pz + tailBase));
            const v128_t d = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(dx, dx), wasm_f32x4_mul(dy, dy)),
                wasm_f32x4_mul(dz, dz));
            const unsigned m = static_cast<unsigned>(
                wasm_i32x4_bitmask(wasm_f32x4_lt(d, vBound)));
            if (m != 0 && checkMask4(tailBase, m)) return true;
        } else {
            const v128_t dx0 = wasm_f32x4_sub(vx, wasm_v128_load(px + tailBase));
            const v128_t dy0 = wasm_f32x4_sub(vy, wasm_v128_load(py + tailBase));
            const v128_t dz0 = wasm_f32x4_sub(vz, wasm_v128_load(pz + tailBase));
            const v128_t d0 = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(dx0, dx0), wasm_f32x4_mul(dy0, dy0)),
                wasm_f32x4_mul(dz0, dz0));
            const v128_t dx1 = wasm_f32x4_sub(vx, wasm_v128_load(px + tailBase + 4));
            const v128_t dy1 = wasm_f32x4_sub(vy, wasm_v128_load(py + tailBase + 4));
            const v128_t dz1 = wasm_f32x4_sub(vz, wasm_v128_load(pz + tailBase + 4));
            const v128_t d1 = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(dx1, dx1), wasm_f32x4_mul(dy1, dy1)),
                wasm_f32x4_mul(dz1, dz1));
            const unsigned m0 = static_cast<unsigned>(
                wasm_i32x4_bitmask(wasm_f32x4_lt(d0, vBound)));
            const unsigned m1 = static_cast<unsigned>(
                wasm_i32x4_bitmask(wasm_f32x4_lt(d1, vBound)));
            if ((m0 | m1) != 0) {
                if (checkMask4(tailBase + 4, m1) || checkMask4(tailBase, m0)) return true;
            }
        }
        rem = tailBase;
    }
    while (rem >= 8) {
        rem -= 8;
        const v128_t dx0 = wasm_f32x4_sub(vx, wasm_v128_load(px + rem));
        const v128_t dy0 = wasm_f32x4_sub(vy, wasm_v128_load(py + rem));
        const v128_t dz0 = wasm_f32x4_sub(vz, wasm_v128_load(pz + rem));
        const v128_t d0 = wasm_f32x4_add(
            wasm_f32x4_add(wasm_f32x4_mul(dx0, dx0), wasm_f32x4_mul(dy0, dy0)),
            wasm_f32x4_mul(dz0, dz0));
        const v128_t dx1 = wasm_f32x4_sub(vx, wasm_v128_load(px + rem + 4));
        const v128_t dy1 = wasm_f32x4_sub(vy, wasm_v128_load(py + rem + 4));
        const v128_t dz1 = wasm_f32x4_sub(vz, wasm_v128_load(pz + rem + 4));
        const v128_t d1 = wasm_f32x4_add(
            wasm_f32x4_add(wasm_f32x4_mul(dx1, dx1), wasm_f32x4_mul(dy1, dy1)),
            wasm_f32x4_mul(dz1, dz1));
        const unsigned m0 = static_cast<unsigned>(
            wasm_i32x4_bitmask(wasm_f32x4_lt(d0, vBound)));
        const unsigned m1 = static_cast<unsigned>(
            wasm_i32x4_bitmask(wasm_f32x4_lt(d1, vBound)));
        if ((m0 | m1) != 0) {
            if (checkMask4(rem + 4, m1) || checkMask4(rem, m0)) return true;
        }
    }
    return false;
#else
    for (std::size_t i = count; i-- > 0;) {
        DSP_INSTRUMENT(++util::instrumentation::local().collisionComparisons);
        if (VerifyExactCollision(pt, ptsData[i], sqrDist)) {
            DSP_INSTRUMENT(++util::instrumentation::local().collisionRejects);
            return true;
        }
    }
    return false;
#endif
}

static void RandomPoses(PositionScratch &scratch, int seed, int maxCount) {
    auto &tmpPoses = scratch.poses;
    auto &tmpDrunk = scratch.drunk;
    util::DotNet35Random dotNet35Random(seed);
    double num = dotNet35Random.nextDouble();
    PushPose(scratch, VectorLF3{});
    int num2 = 6;
    int num3 = 8;
    int num4 = static_cast<int>(num * (num3 - num2) + num2);
    for (int i = 0; i < num4; i++) {
        int num5 = 0;
        while (num5++ < 256) {
            DSP_INSTRUMENT(++util::instrumentation::local().positionCandidates);
            double r[4];
            dotNet35Random.nextDouble4(r);
            double num6 = r[0] * 2.0 - 1.0;
            double num7 = (r[1] * 2.0 - 1.0) * FLATTEN;
            double num8 = r[2] * 2.0 - 1.0;
            double num9 = r[3];
            double num10 = num6 * num6 + num7 * num7 + num8 * num8;
            if (num10 > 1.0 || num10 < 1E-08) {
                DSP_INSTRUMENT(++util::instrumentation::local().unitSphereRejects);
                continue;
            }
            double num11 = std::sqrt(num10);
            num9 = (num9 * (MAX_STEP - MIN_STEP) + MIN_STEP) / num11;
            VectorLF3 vectorLf { num6 * num9, num7 * num9, num8 * num9 };
            if (!CheckCollision(vectorLf, MIN_DIST, scratch)) {
                tmpDrunk.emplace_back(vectorLf);
                PushPose(scratch, vectorLf);
                DSP_INSTRUMENT(++util::instrumentation::local().acceptedPositions);
                if (tmpPoses.size() < maxCount) break;
                return;
            }
        }
    }

    int num12 = 0;
    while (num12++ < 256)
        for (auto &drunk: tmpDrunk) {
            if (dotNet35Random.nextDouble() > 0.7) continue;
            int num13 = 0;
            while (num13++ < 256) {
                DSP_INSTRUMENT(++util::instrumentation::local().positionCandidates);
                double r[4];
                dotNet35Random.nextDouble4(r);
                double num14 = r[0] * 2.0 - 1.0;
                double num15 = (r[1] * 2.0 - 1.0) * FLATTEN;
                double num16 = r[2] * 2.0 - 1.0;
                double num17 = r[3];
                double num18 = num14 * num14 + num15 * num15 + num16 * num16;
                if (num18 > 1.0 || num18 < 1E-08) {
                    DSP_INSTRUMENT(++util::instrumentation::local().unitSphereRejects);
                    continue;
                }
                double num19 = std::sqrt(num18);
                num17 = (num17 * (MAX_STEP - MIN_STEP) + MIN_STEP) / num19;
                VectorLF3 vectorLf2 {
                    drunk.x + num14 * num17, drunk.y + num15 * num17,
                    drunk.z + num16 * num17
                };
                if (!CheckCollision(vectorLf2, MIN_DIST, scratch)) {
                    drunk = vectorLf2;
                    PushPose(scratch, vectorLf2);
                    DSP_INSTRUMENT(++util::instrumentation::local().acceptedPositions);
                    if (tmpPoses.size() < maxCount) break;
                    return;
                }
            }
        }
}

static int GenerateTempPoses(PositionScratch &scratch, int seed, int targetCount) {
    scratch.poses.clear();
    scratch.drunk.clear();
    std::fill_n(scratch.fx, 16, 1e10f);
    auto maxPoints = targetCount > 0
                     ? std::min(static_cast<std::size_t>(targetCount) * 4, MAX_WALK_POINTS)
                     : MAX_WALK_POINTS;
    if (scratch.poses.capacity() < maxPoints) {
        scratch.poses.reserve(maxPoints);
    }
    RandomPoses(scratch, seed, targetCount * 4);
    auto &tmpPoses = scratch.poses;
    auto resultingSize = tmpPoses.size();
    auto firstRemoved = tmpPoses.size();
    for (int num = static_cast<int>(tmpPoses.size()) - 1; num >= 0; num--) {
        if ((num % 4) == 0) continue;
        firstRemoved = static_cast<std::size_t>(num);
        --resultingSize;
        if (resultingSize <= static_cast<std::size_t>(targetCount)) break;
    }
    if (firstRemoved < tmpPoses.size()) {
        auto write = firstRemoved;
        for (auto read = firstRemoved; read < tmpPoses.size(); ++read) {
            if ((read % 4) != 0) continue;
            tmpPoses[write++] = tmpPoses[read];
        }
        tmpPoses.resize(resultingSize);
    }
    return static_cast<int>(tmpPoses.size());
}

Galaxy::~Galaxy() {
    for (auto *s: stars) {
        if (s) s->release();
    }
}

void Galaxy::release() {
    gpool->release(this);
}

bool Galaxy::hasStarName(const std::string &name) const {
    auto hash = std::hash<std::string>{}(name);
    auto count = starNameHashes.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (starNameHashes[i] != hash) continue;
        const auto *star = stars[i];
        if (star != nullptr && star->name == name) return true;
    }
    return false;
}

void Galaxy::addStarName(const std::string &name) {
    starNameHashes.emplace_back(std::hash<std::string>{}(name));
}

bool Galaxy::tryAddStarName(const std::string &name) {
    const auto hash = std::hash<std::string>{}(name);
    const auto count = starNameHashes.size();
    const auto *hashes = starNameHashes.data();
    for (std::size_t i = 0; i < count; ++i) {
        if (hashes[i] != hash) continue;
        const auto *star = stars[i];
        if (star != nullptr && star->name == name) return false;
    }
    starNameHashes.emplace_back(hash);
    return true;
}

void Galaxy::reset() {
    for (auto *star: stars) {
        if (star) star->release();
    }
    stars.clear();
    starNameHashes.clear();
    birthPlanetId = 0;
    birthStarId = 0;
    HabitableCount = 0;
    seed = 0;
    starCount = 0;
    habitableTarget = 0.0f;
}

void Galaxy::ensureAllPlanets() {
    if (habitableTarget == 0.0f) {
        habitableTarget = std::ceil(starCount * 0.29f);
        if (habitableTarget < 11.0f) habitableTarget = 11.0f;
    }
    bool foundEmpty = false;
    for (auto *star: stars) {
        if (star->planets.empty()) foundEmpty = true;
        else if (foundEmpty) {
            // Out-of-order partial generation cannot preserve HabitableCount.
            return;
        }
    }
    if (!foundEmpty) return;
    for (auto *star: stars)
        if (star->planets.empty()) star->createStarPlanets();
}

void Galaxy::ensureAllGas() {
    ensureAllPlanets();
    for (auto *star: stars)
        for (auto *planet: star->planets)
            planet->generateGas();
}

VeinAmountBatchResult Galaxy::ensureAllVeinAmounts(bool includeTerrainDigest) {
    ensureAllPlanets();
    for (auto *star: stars) {
        for (auto *planet: star->planets) {
            const auto result =
                planet->ensureVeinAmounts(includeTerrainDigest);
            if (result == VeinAmountGenerationResult::Generated) continue;
            return {result, planet->id, planet->algoId};
        }
    }
    return {};
}

Galaxy *Galaxy::create(int algoVersion, int galaxySeed, int starCount) {
    util::DotNet35Random dotNet35Random(galaxySeed);
    if (settings.noPosition) {
        static const VectorLF3 temp;
        dotNet35Random.next();
        auto *galaxy = gpool->alloc();
        galaxy->seed = galaxySeed;
        galaxy->starCount = starCount;
        galaxy->stars.resize(settings.birthOnly ? 1 : starCount);

        auto starCountf = float(starCount);
        auto num = float(dotNet35Random.nextDouble());
        auto num2 = float(dotNet35Random.nextDouble());
        auto num3 = float(dotNet35Random.nextDouble());
        auto num4 = float(dotNet35Random.nextDouble());
        auto num5 = int(std::ceil(0.01f * starCountf + num * 0.3f));
        auto num6 = int(std::ceil(0.01f * starCountf + num2 * 0.3f));
        auto num7 = int(std::ceil(0.016f * starCountf + num3 * 0.4f));
        auto num8 = int(std::ceil(0.013f * starCountf + num4 * 1.4f));
        auto num9 = starCount - num5;
        auto num10 = num9 - num6;
        auto num11 = num10 - num7;
        auto num12 = (num11 - 1) / num8;
        auto num13 = num12 / 2;

        for (int i = 0; i < starCount; i++) {
            auto seed = dotNet35Random.next();
            if (i == 0) {
                galaxy->stars[i] = Star::createBirthStar(galaxy, seed);
                galaxy->birthStarId = galaxy->stars[i]->id;
                if (settings.birthOnly) break;
                continue;
            }

            auto needSpectr = ESpectrType::X;
            if (i == 3)
                needSpectr = ESpectrType::M;
            else if (i == num11 - 1) needSpectr = ESpectrType::O;
            auto needtype = EStarType::MainSeqStar;
            if (i % num12 == num13) needtype = EStarType::GiantStar;
            if (i >= num9)
                needtype = EStarType::BlackHole;
            else if (i >= num10)
                needtype = EStarType::NeutronStar;
            else if (i >= num11) needtype = EStarType::WhiteDwarf;
            galaxy->stars[i] = Star::createStar(galaxy, temp, i + 1, seed, needtype, needSpectr);
        }
        if (settings.hasPlanets) {
            galaxy->ensureAllPlanets();
        }
        return galaxy;
    }
    starCount = GenerateTempPoses(positionScratch, dotNet35Random.next(), starCount);
    auto &tmpPoses = positionScratch.poses;
    if (starCount <= 0) { return nullptr; }

    auto *galaxy = gpool->alloc();
    galaxy->seed = galaxySeed;
    galaxy->starCount = starCount;
    galaxy->stars.resize(settings.birthOnly ? 1 : starCount);

    auto starCountf = float(starCount);
    auto num = float(dotNet35Random.nextDouble());
    auto num2 = float(dotNet35Random.nextDouble());
    auto num3 = float(dotNet35Random.nextDouble());
    auto num4 = float(dotNet35Random.nextDouble());
    auto num5 = int(std::ceil(0.01f * starCountf + num * 0.3f));
    auto num6 = int(std::ceil(0.01f * starCountf + num2 * 0.3f));
    auto num7 = int(std::ceil(0.016f * starCountf + num3 * 0.4f));
    auto num8 = int(std::ceil(0.013f * starCountf + num4 * 1.4f));
    auto num9 = starCount - num5;
    auto num10 = num9 - num6;
    auto num11 = num10 - num7;
    auto num12 = (num11 - 1) / num8;
    auto num13 = num12 / 2;

    for (int i = 0; i < starCount; i++) {
        auto seed = dotNet35Random.next();
        if (i == 0) {
            galaxy->stars[i] = Star::createBirthStar(galaxy, seed);
            galaxy->birthStarId = galaxy->stars[i]->id;
            if (settings.birthOnly) break;
            continue;
        }

        auto needSpectr = ESpectrType::X;
        if (i == 3)
            needSpectr = ESpectrType::M;
        else if (i == num11 - 1) needSpectr = ESpectrType::O;
        auto needtype = EStarType::MainSeqStar;
        if (i % num12 == num13) needtype = EStarType::GiantStar;
        if (i >= num9)
            needtype = EStarType::BlackHole;
        else if (i >= num10)
            needtype = EStarType::NeutronStar;
        else if (i >= num11) needtype = EStarType::WhiteDwarf;
        galaxy->stars[i] = Star::createStar(galaxy, tmpPoses[i], i + 1, seed, needtype, needSpectr);
    }
    if (settings.hasPlanets) {
        galaxy->ensureAllPlanets();
    }
    return galaxy;
}

int Galaxy::GeneratePoses(int algoVersion, int galaxySeed, int starCount, std::vector<VectorLF3> &poses) {
    util::DotNet35Random dotNet35Random(galaxySeed);
    auto result = GenerateTempPoses(positionScratch, dotNet35Random.next(), starCount);
    poses.assign(positionScratch.poses.begin(), positionScratch.poses.end());
    return result;
}

}
