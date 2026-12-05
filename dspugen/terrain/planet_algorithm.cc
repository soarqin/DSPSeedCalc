#include "planet_algorithm.hh"

#include "../util/dotnet35random.hh"
#include "../util/maths.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#if defined(__AVX2__)
#include <immintrin.h>
#define DSP_HAS_TERRAIN_SIMD 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define DSP_HAS_TERRAIN_SIMD 1
#endif

namespace dspugen::terrain {

namespace {

inline double fastFloorDouble(double value) {
#if defined(__AVX2__)
    const __m128d v = _mm_set_sd(value);
    return _mm_cvtsd_f64(_mm_floor_sd(v, v));
#elif defined(__wasm_simd128__)
    return std::floor(value);
#else
    if (value >= -2147483648.0 && value < 2147483648.0) {
        const int i = static_cast<int>(value);
        const int adjust = (value < static_cast<double>(i)) ? 1 : 0;
        return static_cast<double>(i - adjust);
    }
    return std::floor(value);
#endif
}

#if defined(__AVX2__)
constexpr std::size_t kSimdLanes = 4;
using SimdD = __m256d;
inline SimdD simdSet1(double v) { return _mm256_set1_pd(v); }
inline SimdD simdLoad(const double *p) { return _mm256_loadu_pd(p); }
inline void simdStore(double *p, SimdD v) { _mm256_storeu_pd(p, v); }
inline SimdD simdAdd(SimdD a, SimdD b) { return _mm256_add_pd(a, b); }
inline SimdD simdSub(SimdD a, SimdD b) { return _mm256_sub_pd(a, b); }
inline SimdD simdMul(SimdD a, SimdD b) { return _mm256_mul_pd(a, b); }
inline SimdD simdDiv(SimdD a, SimdD b) { return _mm256_div_pd(a, b); }
inline SimdD simdFloor(SimdD a) { return _mm256_floor_pd(a); }
inline SimdD simdAbs(SimdD a) {
    return _mm256_and_pd(a, _mm256_castsi256_pd(_mm256_set1_epi64x(0x7fffffffffffffffLL)));
}
inline int simdMaskLe(SimdD a, SimdD b) {
    return _mm256_movemask_pd(_mm256_cmp_pd(a, b, _CMP_LE_OQ));
}
inline int simdMaskLt(SimdD a, SimdD b) {
    return _mm256_movemask_pd(_mm256_cmp_pd(a, b, _CMP_LT_OQ));
}
inline SimdD simdNoise(const SimplexNoise &n, SimdD x, SimdD y, SimdD z) {
    return n.Noise4xVec(x, y, z);
}
inline SimdD simdFbm(const SimplexNoise &n, SimdD x, SimdD y, SimdD z,
                     int oct, double dAmp = 0.5, double dWLen = 2.0) {
    return n.Noise3DFBM4vVec(x, y, z, oct, dAmp, dWLen);
}
inline void simdRidgedAndFbm(const SimplexNoise &n, SimdD x, SimdD y, SimdD z,
                             int oct, double rAmp, double rInit, double fAmp,
                             double fInit, double dWLen, SimdD &rOut,
                             SimdD &fOut) {
    n.RidgedAndFBM3D4vVec(x, y, z, oct, rAmp, rInit, fAmp, fInit, dWLen, rOut, fOut);
}
#elif defined(__wasm_simd128__)
constexpr std::size_t kSimdLanes = 2;
using SimdD = v128_t;
inline SimdD simdSet1(double v) { return wasm_f64x2_splat(v); }
inline SimdD simdLoad(const double *p) { return wasm_v128_load(p); }
inline void simdStore(double *p, SimdD v) { wasm_v128_store(p, v); }
inline SimdD simdAdd(SimdD a, SimdD b) { return wasm_f64x2_add(a, b); }
inline SimdD simdSub(SimdD a, SimdD b) { return wasm_f64x2_sub(a, b); }
inline SimdD simdMul(SimdD a, SimdD b) { return wasm_f64x2_mul(a, b); }
inline SimdD simdDiv(SimdD a, SimdD b) { return wasm_f64x2_div(a, b); }
inline SimdD simdFloor(SimdD a) { return wasm_f64x2_floor(a); }
inline SimdD simdAbs(SimdD a) { return wasm_f64x2_abs(a); }
inline int simdMaskLe(SimdD a, SimdD b) {
    return wasm_i64x2_bitmask(wasm_f64x2_le(a, b));
}
inline int simdMaskLt(SimdD a, SimdD b) {
    return wasm_i64x2_bitmask(wasm_f64x2_lt(a, b));
}
inline SimdD simdNoise(const SimplexNoise &n, SimdD x, SimdD y, SimdD z) {
    return n.Noise2xVec(x, y, z);
}
inline SimdD simdFbm(const SimplexNoise &n, SimdD x, SimdD y, SimdD z,
                     int oct, double dAmp = 0.5, double dWLen = 2.0) {
    return n.Noise3DFBM2vVec(x, y, z, oct, dAmp, dWLen);
}
inline void simdRidgedAndFbm(const SimplexNoise &n, SimdD x, SimdD y, SimdD z,
                             int oct, double rAmp, double rInit, double fAmp,
                             double fInit, double dWLen, SimdD &rOut,
                             SimdD &fOut) {
    n.RidgedAndFBM3D2vVec(x, y, z, oct, rAmp, rInit, fAmp, fInit, dWLen, rOut, fOut);
}
#endif

#if defined(DSP_HAS_TERRAIN_SIMD)
inline SimdD simdLevelize(SimdD value) {
    const SimdD whole = simdFloor(value);
    SimdD frac = simdSub(value, whole);
    frac = simdMul(simdMul(simdSub(simdSub(simdSet1(3.0), frac), frac), frac), frac);
    return simdAdd(whole, frac);
}

inline void loadScaledVerts(const Vector3 *vertices, const int *indices,
                            std::size_t idx, double radiusD,
                            int outIdx[kSimdLanes], SimdD &vx, SimdD &vy,
                            SimdD &vz) {
    alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
    for (std::size_t l = 0; l < kSimdLanes; ++l) {
        const int vi = indices == nullptr ? static_cast<int>(idx + l) : indices[idx + l];
        outIdx[l] = vi;
        const auto &v = vertices[static_cast<std::size_t>(vi)];
        sx[l] = static_cast<double>(v.x);
        sy[l] = static_cast<double>(v.y);
        sz[l] = static_cast<double>(v.z);
    }
    const SimdD vr = simdSet1(radiusD);
    vx = simdMul(simdLoad(sx), vr);
    vy = simdMul(simdLoad(sy), vr);
    vz = simdMul(simdLoad(sz), vr);
}

// Evaluates 2-octave FBM (deltaAmp=0.5, deltaWLen=2.0, initialAmp=0.5) for
// exactly 2 vertices in a single 4-wide AVX2 Noise4xVec call.
inline void simdFbm2OctPair(const SimplexNoise &noise,
                            double x0, double y0, double z0,
                            double x1, double y1, double z1,
                            double &out0, double &out1) {
#if defined(__AVX2__)
    alignas(32) double s[4];
    _mm256_store_pd(
        s, noise.Noise4xVec(_mm256_setr_pd(x0, x0 * 2.0, x1, x1 * 2.0),
                            _mm256_setr_pd(y0, y0 * 2.0, y1, y1 * 2.0),
                            _mm256_setr_pd(z0, z0 * 2.0, z1, z1 * 2.0)));
    out0 = s[0] * 0.5 + s[1] * 0.25;
    out1 = s[2] * 0.5 + s[3] * 0.25;
#else
    out0 = noise.Noise3DFBM(x0, y0, z0, 2);
    out1 = noise.Noise3DFBM(x1, y1, z1, 2);
#endif
}
#endif

inline double levelize(double value, double level = 1.0, double offset = 0.0) {
    value = value / level - offset;
    auto whole = fastFloorDouble(value);
    auto fraction = value - whole;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    value = whole + fraction;
    return (value + offset) * level;
}

inline double levelize2(double value, double level = 1.0, double offset = 0.0) {
    value = value / level - offset;
    auto whole = fastFloorDouble(value);
    auto fraction = value - whole;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    value = whole + fraction;
    return (value + offset) * level;
}

inline double levelize3(double value, double level = 1.0, double offset = 0.0) {
    value = value / level - offset;
    auto whole = fastFloorDouble(value);
    auto fraction = value - whole;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    value = whole + fraction;
    return (value + offset) * level;
}

inline double levelize4(double value, double level = 1.0, double offset = 0.0) {
    value = value / level - offset;
    auto whole = fastFloorDouble(value);
    auto fraction = value - whole;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    fraction = (3.0 - fraction - fraction) * fraction * fraction;
    value = whole + fraction;
    return (value + offset) * level;
}

inline double lerpUnclamped(double a, double b, double t) {
    return a + (b - a) * t;
}

// Mathf.Lerp is a single managed expression: Mono evaluates it in double and
// rounds once, when the float32 return value is produced.
inline float mathfLerp(float a, float b, float t) {
    t = util::mathfClamp01(t);
    return static_cast<float>(static_cast<double>(a) +
                              (static_cast<double>(b) - static_cast<double>(a)) *
                                  static_cast<double>(t));
}

inline float mathfCos(float value) {
    return static_cast<float>(std::cos(static_cast<double>(value)));
}

inline float mathfPow(float value, float power) {
    return static_cast<float>(std::pow(static_cast<double>(value),
                                       static_cast<double>(power)));
}

// Mathf.Sign is (f >= 0f) ? 1f : -1f, so zero yields +1 rather than 0.
inline float mathfSign(float value) {
    return (value >= 0.0f) ? 1.0f : -1.0f;
}

// Mono keeps float32 values on the evaluation stack in double precision and
// rounds only when one is stored to a float32 location, so each managed
// statement below rounds exactly once, at its assignment.
inline float terrainCurve(float value) {
    auto curve = static_cast<float>(
        static_cast<double>(mathfCos(static_cast<float>(
            static_cast<double>(value) * static_cast<double>(MathfPi)))) *
        static_cast<double>(1.1f));
    curve = static_cast<float>(static_cast<double>(mathfSign(curve)) *
                               static_cast<double>(mathfPow(curve, 4.0f)));
    return util::mathfClamp(curve, -1.0f, 1.0f);
}

struct SphericVector {
    double x;
    double y;
    double z;

    [[nodiscard]] double magnitude() const {
        return std::sqrt(x * x + y * y + z * z);
    }
};

// RandomTable is built from mscorlib System.Random, not the game's
// DotNet35Random (the two generators use different inextp values).  Keep this
// private compatibility copy local to terrain generation so the existing game
// RNG implementation remains unchanged.
class SystemRandomCompat {
public:
    explicit SystemRandomCompat(int seed) {
        auto num = 161803398 -
                   ((seed == std::numeric_limits<int>::min())
                        ? std::numeric_limits<int>::max()
                        : std::abs(seed));
        seedArray[55] = num;
        int num2 = 1;
        int index = 0;
        for (int i = 1; i < 55; ++i) {
            index += 21;
            if (index >= 55) index -= 55;
            seedArray[index] = num2;
            num2 = num - num2;
            if (num2 < 0) num2 += std::numeric_limits<int>::max();
            num = seedArray[index];
        }
        for (int j = 1; j < 5; ++j) {
            for (int k = 1; k < 56; ++k) {
                int index2 = k + 30;
                if (index2 >= 55) index2 -= 55;
                auto value = seedArray[k] - seedArray[1 + index2];
                if (value < 0) value += std::numeric_limits<int>::max();
                seedArray[k] = value;
            }
        }
    }

    [[nodiscard]] double nextDouble() {
        int index = ++inext;
        if (index >= 56) index = 1;
        int index2 = ++inextp;
        if (index2 >= 56) index2 = 1;
        auto value = seedArray[index] - seedArray[index2];
        if (value == std::numeric_limits<int>::max()) --value;
        if (value < 0) value += std::numeric_limits<int>::max();
        seedArray[index] = value;
        inext = index;
        inextp = index2;
        return static_cast<double>(value) * 4.656612875245797E-10;
    }

private:
    int inext = 0;
    int inextp = 21;
    int seedArray[56]{};
};

double randomNormal(SystemRandomCompat &random) {
    auto value = random.nextDouble();
    auto angle = random.nextDouble() * 3.14159265358979323846 * 2.0;
    return std::sqrt(-2.0 * std::log(1.0 - value)) * std::sin(angle);
}

const std::array<SphericVector, 65536> &sphericNormalTable() {
    static const auto table = [] {
        std::array<SphericVector, 65536> values{};
        SystemRandomCompat random(1001);
        for (auto &value : values) {
            double x;
            double y;
            double z;
            double normal;
            double lengthSquared;
            while (true) {
                x = random.nextDouble() * 2.0 - 1.0;
                y = random.nextDouble() * 2.0 - 1.0;
                z = random.nextDouble() * 2.0 - 1.0;
                normal = randomNormal(random);
                if (!(normal > 5.0) && !(normal < -5.0)) {
                    lengthSquared = x * x + y * y + z * z;
                    if (!(lengthSquared > 1.0) && !(lengthSquared < 1.0E-06))
                        break;
                }
            }
            auto scale = normal / std::sqrt(lengthSquared);
            x *= scale;
            y *= scale;
            z *= scale;
            value = {x, y, z};
        }
        return values;
    }();
    return table;
}

SphericVector nextSphericNormal(int &seed) {
    auto next = static_cast<std::uint32_t>(seed) + 1U;
    seed = static_cast<int>(next & 65535U);
    return sphericNormalTable()[static_cast<std::size_t>(seed)];
}

// UnityEngine.Vector4.Normalize, for the `new Vector4(x, y, z)` that
// algorithms 4 and 10 build (that constructor leaves w at 0, so w is omitted).
// Vector4.Magnitude is (float)Math.Sqrt(Dot(a, a)) and Vector4.Dot returns
// float32, so the sum of squares is evaluated in double and then narrowed once
// before the square root.
void normalizeUnityVector4(Vector3 &value) {
    const auto dotValue = static_cast<float>(
        static_cast<double>(value.x) * static_cast<double>(value.x) +
        static_cast<double>(value.y) * static_cast<double>(value.y) +
        static_cast<double>(value.z) * static_cast<double>(value.z));
    const auto length = static_cast<float>(std::sqrt(static_cast<double>(dotValue)));
    if (length > 1.0E-05f) {
        value.x /= length;
        value.y /= length;
        value.z /= length;
    } else {
        value = {};
    }
}

inline double remap(double sourceMin, double sourceMax, double targetMin,
                    double targetMax, double value) {
    return (value - sourceMin) / (sourceMax - sourceMin) *
               (targetMax - targetMin) +
           targetMin;
}

inline double clamp01(double value) {
    if (value < 0.0) return 0.0;
    if (value > 1.0) return 1.0;
    return value;
}

inline double clampDouble(double value, double minimum, double maximum) {
    if (value < minimum) return minimum;
    if (value > maximum) return maximum;
    return value;
}

inline double customMax(double lhs, double rhs) {
    return (!(lhs > rhs)) ? rhs : lhs;
}

inline double curveEvaluate(double value) {
    value /= 0.6;
    if (value >= 1.0) return 0.0;
    const auto oneMinus = 1.0 - value;
    return std::pow(oneMinus, 3.0) + std::pow(oneMinus, 2.0) * 3.0 * value;
}

template <bool GenerateBiomes>
inline void writeTerrain(std::uint16_t *heightData, std::uint8_t *biomoData,
                         int index, double radiusD, double height,
                         double biome, double bias) {
    heightData[static_cast<std::size_t>(index)] = util::narrowToUInt16(
        (radiusD + height + bias) * 100.0);
    if constexpr (GenerateBiomes) {
        auto biomeFloat = static_cast<float>(biome * 100.0);
        biomoData[static_cast<std::size_t>(index)] = util::narrowToUInt8(
            util::mathfClamp(biomeFloat, 0.0f, 200.0f));
    }
}

}

TerrainGenerationResult TerrainEvaluator::init(int algorithmId, int seed,
                                               float planetRadius,
                                               double inModX, double inModY,
                                               bool needBiomes) {
    if (algorithmId < 0 || algorithmId > 14)
        return TerrainGenerationResult::UnsupportedAlgorithm;
    algoId = algorithmId;
    radius = planetRadius;
    radiusD = static_cast<double>(planetRadius);
    modX = inModX;
    modY = inModY;

    switch (algorithmId) {
    case 0:
        constHeight = util::narrowToUInt16(radiusD * 100.0);
        return TerrainGenerationResult::Generated;
    case 1:
    case 3:
    case 5:
    case 6:
    case 7:
    case 9: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        return TerrainGenerationResult::Generated;
    }
    case 2: {
        const double mx = (3.0 - modX - modX) * modX * modX;
        const double num5 = 1.0 + 1.3 * modY;
        param0 = 0.0035 * num5;
        param1 = (0.025 * mx + 0.0035 * (1.0 - mx)) * num5;
        param2 = 0.0035 * num5;
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        const int secondSeed = random.next();
        // noise1 is read only when generating biomes.
        if (needBiomes) noise1.init(secondSeed);
        return TerrainGenerationResult::Generated;
    }
    case 4: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        int num6 = random.next();
        for (int i = 0; i < 80; ++i) {
            const auto vectorLF = nextSphericNormal(num6);
            Vector3 vector{static_cast<float>(vectorLF.x),
                           static_cast<float>(vectorLF.y),
                           static_cast<float>(vectorLF.z)};
            normalizeUnityVector4(vector);
            vector = vector * radius;
            float w = static_cast<float>(vectorLF.magnitude()) * 8.0f + 8.0f;
            w *= w;
            const auto k = static_cast<std::size_t>(i);
            circleX[k] = static_cast<double>(vector.x);
            circleY[k] = static_cast<double>(vector.y);
            circleZ[k] = static_cast<double>(vector.z);
            circleW[k] = static_cast<double>(w);
            circleHeight[k] =
                random.nextDouble() * 0.4 + 0.20000000298023224;
        }
        return TerrainGenerationResult::Generated;
    }
    case 8: {
        param0 = 0.002 * modX;
        param1 = 0.002 * modX * modX * 6.66667;
        param2 = 0.002 * modX;
        param3 = static_cast<double>(static_cast<float>(modY)) *
                 static_cast<double>(0.01f);
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        return TerrainGenerationResult::Generated;
    }
    case 10: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        noise2.init(random.next());
        noise3.init(random.next());
        int tableSeed = random.next();
        for (std::size_t k = 0; k < 10; ++k) {
            const auto normal = nextSphericNormal(tableSeed);
            Vector3 vector{static_cast<float>(normal.x),
                           static_cast<float>(normal.y),
                           static_cast<float>(normal.z)};
            normalizeUnityVector4(vector);
            vector = vector * radius;
            ellipseX[k] = static_cast<double>(vector.x);
            ellipseY[k] = static_cast<double>(vector.y);
            ellipseZ[k] = static_cast<double>(vector.z);
            const auto w = static_cast<float>(random.nextDouble() * 10.0 + 40.0);
            // (double)(ellipses[k].w * ellipses[k].w): stays in double.
            ellipseR2[k] = static_cast<double>(w) * static_cast<double>(w);
            if (random.nextDouble() > 0.5)
                ellipseEcc[k] = remap(0.0, 1.0, 3.0, 5.0, random.nextDouble());
            else
                ellipseEcc[k] = remap(0.0, 1.0, 0.2, 1.0 / 3.0, random.nextDouble());
            ellipseHeight[k] = remap(0.0, 1.0, 1.0, 2.0, random.nextDouble());
        }
        return TerrainGenerationResult::Generated;
    }
    case 11: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        noise2.init(random.next());
        param0 = 0.002 * modX;
        param1 = 0.002 * modX * 4.0;
        return TerrainGenerationResult::Generated;
    }
    case 12: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        param0 = 1.1 * modX;
        return TerrainGenerationResult::Generated;
    }
    case 13: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        param0 = 0.007 * modX;
        return TerrainGenerationResult::Generated;
    }
    case 14: {
        util::DotNet35Random random(seed);
        noise0.init(random.next());
        noise1.init(random.next());
        noise2.init(random.next());
        noise3.init(random.next());
        return TerrainGenerationResult::Generated;
    }
    default:
        return TerrainGenerationResult::UnsupportedAlgorithm;
    }
}

void TerrainEvaluator::evaluate(PlanetRawData &data, bool generateBiomes,
                                const int *indices,
                                std::size_t indexCount) const {
    const auto count = indices == nullptr
                           ? static_cast<std::size_t>(data.dataLength())
                           : indexCount;
    if (generateBiomes)
        dispatch<true>(data, indices, count);
    else
        dispatch<false>(data, indices, count);
}

void TerrainEvaluator::evaluateHeights(PlanetRawData &data, const int *indices,
                                       std::size_t indexCount) const {
    dispatch<false>(data, indices, indexCount);
}

template <bool GenerateBiomes>
void TerrainEvaluator::dispatch(PlanetRawData &data, const int *indices,
                                std::size_t count) const {
    switch (algoId) {
    case 0: eval0<GenerateBiomes>(data, indices, count); break;
    case 1: eval1<GenerateBiomes>(data, indices, count); break;
    case 2: eval2<GenerateBiomes>(data, indices, count); break;
    case 3: eval3<GenerateBiomes>(data, indices, count); break;
    case 4: eval4<GenerateBiomes>(data, indices, count); break;
    case 5: eval5<GenerateBiomes>(data, indices, count); break;
    case 6: eval6<GenerateBiomes>(data, indices, count); break;
    case 7: eval7<GenerateBiomes>(data, indices, count); break;
    case 8: eval8<GenerateBiomes>(data, indices, count); break;
    case 9: eval9<GenerateBiomes>(data, indices, count); break;
    case 10: eval10<GenerateBiomes>(data, indices, count); break;
    case 11: eval11<GenerateBiomes>(data, indices, count); break;
    case 12: eval12<GenerateBiomes>(data, indices, count); break;
    case 13: eval13<GenerateBiomes>(data, indices, count); break;
    case 14: eval14<GenerateBiomes>(data, indices, count); break;
    default: break;
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval0(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    for (std::size_t idx = 0; idx < count; ++idx) {
        const auto i = static_cast<std::size_t>(
            indices == nullptr ? static_cast<int>(idx) : indices[idx]);
        heightData[i] = constHeight;
        if constexpr (GenerateBiomes) biomoData[i] = 0;
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval1(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    constexpr double num = 0.01;
    constexpr double num2 = 0.012;
    constexpr double num3 = 0.01;
    constexpr double num4 = 3.0;
    constexpr double num5 = -0.2;
    constexpr double num6 = 0.9;
    constexpr double num7 = 0.5;
    constexpr double num8 = 2.5;
    constexpr double num9 = 0.3;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double n0, double n1, double nB) {
        const double num17 = n0 * num4 + num5;
        const double num18 = n1 * num4 * num6 + num7;
        const double num19 = ((num18 > 0.0) ? (num18 * 0.5) : num18);
        const double num20 = num17 + num19;
        const double num21 = ((num20 > 0.0) ? (num20 * 0.5) : (num20 * 1.6));
        const double num15 = ((num21 > 0.0) ? levelize3(num21, 0.7)
                                            : levelize2(num21, 0.5));
        double num16 = 0.0;
        if constexpr (GenerateBiomes) {
            const double num23 = nB * 0.6 - 0.3;
            const double num24 = num21 * num8 + num23 + num9;
            num16 = ((num24 < 1.0) ? num24
                                   : ((num24 - 1.0) * 0.8 + 1.0));
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num15, num16, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD xN = simdMul(vx, simdSet1(num));
        const SimdD yN = simdMul(vy, simdSet1(num2));
        const SimdD zN = simdMul(vz, simdSet1(num3));
        alignas(32) double a0[kSimdLanes], a1[kSimdLanes], aB[kSimdLanes]{};
        simdStore(a0, simdFbm(noise0, xN, yN, zN, 6));
        const SimdD s25 = simdSet1(0.0025);
        simdStore(a1, simdFbm(noise1, simdMul(vx, s25), simdMul(vy, s25),
                              simdMul(vz, s25), 3));
        if constexpr (GenerateBiomes) {
            simdStore(aB, simdFbm(noise1, simdMul(xN, simdSet1(2.5)),
                                  simdMul(yN, simdSet1(8.0)),
                                  simdMul(zN, simdSet1(2.5)), 2));
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], a0[l], a1[l], aB[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num12 = static_cast<double>(vertex.x) * radiusD;
        const double num13 = static_cast<double>(vertex.y) * radiusD;
        const double num14 = static_cast<double>(vertex.z) * radiusD;
        const double n0 = noise0.Noise3DFBM(
            num12 * num, num13 * num2, num14 * num3, 6);
        const double n1 = noise1.Noise3DFBM(
            num12 * 0.0025, num13 * 0.0025, num14 * 0.0025, 3);
        double nB = 0.0;
        if constexpr (GenerateBiomes) {
            nB = noise1.Noise3DFBM(
                num12 * num * 2.5, num13 * num2 * 8.0,
                num14 * num3 * 2.5, 2);
        }
        finish(i, n0, n1, nB);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval2(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    const double num = param0;
    const double num2 = param1;
    const double num3 = param2;
    constexpr double num4 = 3.0;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double vyRaw, double num14, double num15) {
        const double value = num14 * num4 + num4 * 0.4;
        const double num16 = 0.6 / (std::abs(value) + 0.6) - 0.25;
        const double num17 = ((num16 < 0.0) ? (num16 * 0.3) : num16);
        double num13 = 0.0;
        if constexpr (GenerateBiomes) {
            const double num18 = std::pow(std::abs(vyRaw * 1.01), 3.0) * 1.0;
            const double num19 = ((num15 < 0.0) ? 0.0 : num15);
            const double num20 = ((num18 > 1.0) ? 1.0 : num18);
            num13 = num17 * 1.5 + num19 * 1.0 + num20;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num17, num13, 0.1);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD xN = simdMul(vx, simdSet1(num));
        const SimdD yN = simdMul(vy, simdSet1(num2));
        const SimdD zN = simdMul(vz, simdSet1(num3));
        alignas(32) double a14[kSimdLanes], a15[kSimdLanes]{};
        simdStore(a14, simdFbm(noise0, xN, yN, zN, 6, 0.45, 1.8));
        if constexpr (GenerateBiomes) {
            const SimdD v2 = simdSet1(2.0);
            simdStore(a15, simdFbm(noise1, simdMul(xN, v2), simdMul(yN, v2),
                                   simdMul(zN, v2), 3));
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l],
                   static_cast<double>(vertices[static_cast<std::size_t>(vi[l])].y),
                   a14[l], a15[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num8 = static_cast<double>(vertex.x) * radiusD;
        const double num9 = static_cast<double>(vertex.y) * radiusD;
        const double num10 = static_cast<double>(vertex.z) * radiusD;
        const double num14 = noise0.Noise3DFBM(
            num8 * num, num9 * num2, num10 * num3, 6, 0.45, 1.8);
        double num15 = 0.0;
        if constexpr (GenerateBiomes) {
            num15 = noise1.Noise3DFBM(
                num8 * num * 2.0, num9 * num2 * 2.0,
                num10 * num3 * 2.0, 3);
        }
        finish(i, static_cast<double>(vertex.y), num14, num15);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval3(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    constexpr double num = 0.007;
    constexpr double num2 = 0.007;
    constexpr double num3 = 0.007;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finishFromNum17 = [&](int i, double num15, double num17, double num13) {
        const double b = ((!(num17 > 0.0))
                              ? static_cast<double>(mathfLerp(
                                    -1.0f, 0.0f, static_cast<float>(static_cast<double>(static_cast<float>(num17)) + static_cast<double>(1.0f))))
                              : ((!(num17 > 1.0))
                                     ? static_cast<double>(mathfLerp(
                                           0.0f, 0.3f, static_cast<float>(num17))) +
                                           num13 * 0.1
                                     : ((num17 > 2.0)
                                            ? static_cast<double>(mathfLerp(
                                                  1.2f, 2.0f,
                                                  static_cast<float>(static_cast<double>(static_cast<float>(num17)) - static_cast<double>(2.0f)))) +
                                                  num13 * 0.12
                                            : static_cast<double>(mathfLerp(
                                                  0.3f, 1.2f,
                                                  static_cast<float>(static_cast<double>(static_cast<float>(num17)) - static_cast<double>(1.0f)))) +
                                                  num13 * 0.12)));
        const double a = ((!(num17 > 0.0))
                              ? static_cast<double>(mathfLerp(
                                    -4.0f, 0.0f, static_cast<float>(static_cast<double>(static_cast<float>(num17)) + static_cast<double>(1.0f))))
                              : ((!(num17 > 1.0))
                                     ? static_cast<double>(mathfLerp(
                                           0.0f, 0.3f, static_cast<float>(num17))) +
                                           num13 * 0.1
                                     : ((num17 > 2.0)
                                            ? static_cast<double>(mathfLerp(
                                                  1.4f, 2.7f,
                                                  static_cast<float>(static_cast<double>(static_cast<float>(num17)) - static_cast<double>(2.0f)))) +
                                                  num13 * 0.12
                                            : static_cast<double>(mathfLerp(
                                                  0.3f, 1.4f,
                                                  static_cast<float>(static_cast<double>(static_cast<float>(num17)) - static_cast<double>(1.0f)))) +
                                                  num13 * 0.12)));
        const double num9 = lerpUnclamped(a, b, modX);
        double num10 = 0.0;
        if constexpr (GenerateBiomes) {
            if (num15 < 0.0) num15 *= 2.0;
            if (num15 < 1.0) num15 = levelize(num15);
            num10 = static_cast<double>(std::abs(static_cast<float>(num15)));
            num10 = ((num10 > 0.0) ? ((num10 > 2.0) ? 2.0 : num10) : 0.0);
            num10 += ((num10 > 1.8) ? ((0.0 - num13) * 0.8)
                                    : (num13 * 0.2));
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num9, num10, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            const int i = indices == nullptr ? static_cast<int>(idx + l) : indices[idx + l];
            vi[l] = i;
            const auto &vertex = vertices[static_cast<std::size_t>(i)];
            double n6 = static_cast<double>(vertex.x) * radiusD;
            double n7 = static_cast<double>(vertex.y) * radiusD;
            double n8 = static_cast<double>(vertex.z) * radiusD;
            n6 += std::sin(n7 * 0.15) * 3.0;
            n7 += std::sin(n8 * 0.15) * 3.0;
            n8 += std::sin(n6 * 0.15) * 3.0;
            sx[l] = n6;
            sy[l] = n7;
            sz[l] = n8;
        }
        const SimdD xN = simdMul(simdLoad(sx), simdSet1(num));
        const SimdD yN = simdMul(simdLoad(sy), simdSet1(num2));
        const SimdD zN = simdMul(simdLoad(sz), simdSet1(num3));
        alignas(32) double a11[kSimdLanes], a12[kSimdLanes], a14[kSimdLanes]{};
        simdStore(a11, simdFbm(noise0, xN, simdMul(yN, simdSet1(1.1)), zN, 6, 0.5, 1.8));
        simdStore(a12, simdMul(
            simdFbm(noise1,
                    simdAdd(simdMul(xN, simdSet1(1.3)), simdSet1(0.5)),
                    simdAdd(simdMul(yN, simdSet1(2.8)), simdSet1(0.2)),
                    simdAdd(simdMul(zN, simdSet1(1.3)), simdSet1(0.7)), 3),
            simdSet1(2.0)));
        std::size_t posLanes[kSimdLanes];
        std::size_t posCount = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            if (a12[l] > 0.0) posLanes[posCount++] = l;
        }
        if (posCount >= 3 || (kSimdLanes == 2 && posCount == 2)) {
            const SimdD v08 = simdSet1(0.8);
            simdStore(a14, simdMul(
                simdFbm(noise1, simdMul(xN, v08), simdMul(yN, v08),
                        simdMul(zN, v08), 2),
                simdSet1(2.0)));
        } else if (posCount == 2) {
            const auto l0 = posLanes[0], l1 = posLanes[1];
            double r0, r1;
            simdFbm2OctPair(noise1,
                            sx[l0] * num * 0.8, sy[l0] * num2 * 0.8, sz[l0] * num3 * 0.8,
                            sx[l1] * num * 0.8, sy[l1] * num2 * 0.8, sz[l1] * num3 * 0.8,
                            r0, r1);
            a14[l0] = r0 * 2.0;
            a14[l1] = r1 * 2.0;
        } else if (posCount == 1) {
            const auto l0 = posLanes[0];
            a14[l0] = noise1.Noise3DFBM(
                sx[l0] * num * 0.8, sy[l0] * num2 * 0.8,
                sz[l0] * num3 * 0.8, 2) * 2.0;
        }
        double a15[kSimdLanes], a17[kSimdLanes];
        std::size_t need13Lanes[kSimdLanes];
        std::size_t need13Count = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double num15 = a11[l] * 2.0 + 0.92;
            if (a12[l] > 0.0) {
                const double num16 = a12[l] * static_cast<double>(std::abs(static_cast<float>(
                    static_cast<double>(static_cast<float>(a14[l])) +
                    static_cast<double>(0.5f))));
                num15 += static_cast<double>(util::mathfClamp01(
                    static_cast<float>(num16 - 0.35) * 1.0f));
            }
            if (num15 < 0.0) num15 *= 2.0;
            double num17 = levelize2(num15);
            if (num17 > 0.0) {
                num17 = lerpUnclamped(levelize4(num17), num17, modX);
            }
            a15[l] = num15;
            a17[l] = num17;
            if (GenerateBiomes || num17 > 0.0)
                need13Lanes[need13Count++] = l;
        }
        alignas(32) double a13[kSimdLanes]{};
        if (GenerateBiomes || need13Count >= 3 || (kSimdLanes == 2 && need13Count == 2)) {
            simdStore(a13, simdMul(
                simdFbm(noise1, simdMul(xN, simdSet1(6.0)),
                        simdMul(yN, simdSet1(12.0)),
                        simdMul(zN, simdSet1(6.0)), 2),
                simdSet1(2.0)));
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                if (GenerateBiomes || a17[l] > 0.0)
                    a13[l] = lerpUnclamped(a13[l], a13[l] * 0.1, modX);
        } else if (need13Count == 2) {
            const auto l0 = need13Lanes[0], l1 = need13Lanes[1];
            double r0, r1;
            simdFbm2OctPair(noise1,
                            sx[l0] * num * 6.0, sy[l0] * num2 * 12.0, sz[l0] * num3 * 6.0,
                            sx[l1] * num * 6.0, sy[l1] * num2 * 12.0, sz[l1] * num3 * 6.0,
                            r0, r1);
            r0 *= 2.0;
            r1 *= 2.0;
            a13[l0] = lerpUnclamped(r0, r0 * 0.1, modX);
            a13[l1] = lerpUnclamped(r1, r1 * 0.1, modX);
        } else if (need13Count == 1) {
            const auto l0 = need13Lanes[0];
            const double raw13 = noise1.Noise3DFBM(
                sx[l0] * num * 6.0, sy[l0] * num2 * 12.0,
                sz[l0] * num3 * 6.0, 2) * 2.0;
            a13[l0] = lerpUnclamped(raw13, raw13 * 0.1, modX);
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finishFromNum17(vi[l], a15[l], a17[l], a13[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        double num6 = static_cast<double>(vertex.x) * radiusD;
        double num7 = static_cast<double>(vertex.y) * radiusD;
        double num8 = static_cast<double>(vertex.z) * radiusD;
        num6 += std::sin(num7 * 0.15) * 3.0;
        num7 += std::sin(num8 * 0.15) * 3.0;
        num8 += std::sin(num6 * 0.15) * 3.0;
        const double num11 = noise0.Noise3DFBM(
            num6 * num * 1.0, num7 * num2 * 1.1,
            num8 * num3 * 1.0, 6, 0.5, 1.8);
        const double num12 = noise1.Noise3DFBM(
            num6 * num * 1.3 + 0.5, num7 * num2 * 2.8 + 0.2,
            num8 * num3 * 1.3 + 0.7, 3) * 2.0;
        double num15 = num11 * 2.0 + 0.92;
        if (num12 > 0.0) {
            const double num14 = noise1.Noise3DFBM(
                num6 * num * 0.8, num7 * num2 * 0.8,
                num8 * num3 * 0.8, 2) * 2.0;
            const double num16 = num12 * static_cast<double>(std::abs(static_cast<float>(
                static_cast<double>(static_cast<float>(num14)) +
                static_cast<double>(0.5f))));
            num15 += static_cast<double>(util::mathfClamp01(
                static_cast<float>(num16 - 0.35) * 1.0f));
        }
        if (num15 < 0.0) num15 *= 2.0;
        double num17 = levelize2(num15);
        if (num17 > 0.0) {
            num17 = lerpUnclamped(levelize4(num17), num17, modX);
        }
        double num13 = 0.0;
        if (GenerateBiomes || num17 > 0.0) {
            num13 = noise1.Noise3DFBM(
                num6 * num * 6.0, num7 * num2 * 12.0,
                num8 * num3 * 6.0, 2) * 2.0;
            num13 = lerpUnclamped(num13, num13 * 0.1, modX);
        }
        finishFromNum17(i, num15, num17, num13);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval4(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    constexpr double num = 0.007;
    constexpr double num2 = 0.007;
    constexpr double num3 = 0.007;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    const double *cx = circleX.data();
    const double *cy = circleY.data();
    const double *cz = circleZ.data();
    const double *cw = circleW.data();
    const double *ch = circleHeight.data();
    auto finish = [&](int j, double num7, double num8, double num9,
                      double num12, double num13) {
        const double num14 = num12 * 1.5;
        const double num15 = num13 * 0.2;
        const double num16 = num14 * 0.08 + num15 * 2.0;
        double num17 = 0.0;
#if defined(DSP_HAS_TERRAIN_SIMD)
        const SimdD v7 = simdSet1(num7);
        const SimdD v8 = simdSet1(num8);
        const SimdD v9 = simdSet1(num9);
        for (int k = 0; k < 80; k += static_cast<int>(kSimdLanes)) {
            const SimdD dx = simdSub(simdLoad(cx + k), v7);
            const SimdD dy = simdSub(simdLoad(cy + k), v8);
            const SimdD dz = simdSub(simdLoad(cz + k), v9);
            const SimdD d2 = simdAdd(simdAdd(simdMul(dx, dx), simdMul(dy, dy)),
                                     simdMul(dz, dz));
            const SimdD wv = simdLoad(cw + k);
            int mask = simdMaskLe(d2, wv);
            if (mask == 0) continue;
            alignas(32) double d2Arr[kSimdLanes];
            simdStore(d2Arr, d2);
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                if (!((mask >> l) & 1)) continue;
                const int kk = k + static_cast<int>(l);
                double num22 = d2Arr[l] / cw[kk] + num15 * 1.2;
                if (num22 < 0.0) num22 = 0.0;
                const double num23 = num22 * num22;
                const double num24 = num23 * num22;
                double num25 = -15.0 * num24 + 21.833333333334 * num23 -
                               7.533333333333 * num22 + 0.7 + num15;
                if (num25 < 0.0) num25 = 0.0;
                num25 *= num25;
                num25 *= ch[kk];
                num17 = ((num17 > num25) ? num17 : num25);
            }
        }
#else
        for (int k = 0; k < 80; ++k) {
            const double num18 = cx[k] - num7;
            const double num19 = cy[k] - num8;
            const double num20 = cz[k] - num9;
            const double num21 = num18 * num18 + num19 * num19 + num20 * num20;
            if (!(num21 > cw[k])) {
                double num22 = num21 / cw[k] + num15 * 1.2;
                if (num22 < 0.0) num22 = 0.0;
                const double num23 = num22 * num22;
                const double num24 = num23 * num22;
                double num25 = -15.0 * num24 + 21.833333333334 * num23 -
                               7.533333333333 * num22 + 0.7 + num15;
                if (num25 < 0.0) num25 = 0.0;
                num25 *= num25;
                num25 *= ch[k];
                num17 = ((num17 > num25) ? num17 : num25);
            }
        }
#endif
        const double num10 = num17 + num16 + 0.2;
        double num11 = 0.0;
        if constexpr (GenerateBiomes) {
            num11 = num14 * 2.0 + 0.8;
            num11 = ((num11 > 2.0) ? 2.0 : ((num11 < 0.0) ? 0.0 : num11));
            num11 += ((num11 > 1.5) ? (0.0 - num17) : num17) * 0.5;
            num11 += num13 * 0.63;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, j, radiusD,
                                     num10, num11, 0.1);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD xN = simdMul(vx, simdSet1(num));
        const SimdD yN = simdMul(vy, simdSet1(num2));
        const SimdD zN = simdMul(vz, simdSet1(num3));
        const SimdD v5 = simdSet1(5.0);
        alignas(32) double a12[kSimdLanes], a13[kSimdLanes];
        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        simdStore(sx, vx);
        simdStore(sy, vy);
        simdStore(sz, vz);
        simdStore(a12, simdFbm(noise0, xN, yN, zN, 4, 0.45, 1.8));
        simdStore(a13, simdFbm(noise1, simdMul(xN, v5), simdMul(yN, v5),
                               simdMul(zN, v5), 4));
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], sx[l], sy[l], sz[l], a12[l], a13[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int j = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(j)];
        const double num7 = static_cast<double>(vertex.x) * radiusD;
        const double num8 = static_cast<double>(vertex.y) * radiusD;
        const double num9 = static_cast<double>(vertex.z) * radiusD;
        const double num12 = noise0.Noise3DFBM(
            num7 * num, num8 * num2, num9 * num3, 4, 0.45, 1.8);
        const double num13 = noise1.Noise3DFBM(
            num7 * num * 5.0, num8 * num2 * 5.0,
            num9 * num3 * 5.0, 4);
        finish(j, num7, num8, num9, num12, num13);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval5(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finishVertex = [&](int i, double num3, double num4, double num5,
                            double num8, double num9, double num10,
                            double num11) {
        double num6 = 0.0;
        double num7 = 0.0;
        double num12 = (0.16 - num11) * 10.0;
        num12 = ((!(num12 > 0.0)) ? 0.0 : ((num12 > 1.0) ? 1.0 : num12));
        num12 *= num12;
        if (num12 > 0.0) {
            double num13 = (noise0.Noise3DFBM(
                num4 * 0.005, num5 * 0.005, num3 * 0.005, 4) + 0.22) * 5.0;
            num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
            num6 -= num12 * 1.2 * num13;
        }
        if (num6 >= 0.0) {
            const double num14 = std::abs(noise1.Noise3DFBM(
                num8 * 1.5, num9 * 1.5, num10 * 1.5, 2));
            num6 += num11 * 0.25 + num14 * 0.6;
        }
        num6 -= 0.1;
        if constexpr (GenerateBiomes) {
            const double num15 = noise0.Noise3DFBM(
                num5 * 0.06, num4 * 0.06, num3 * 0.06, 2);
            num7 = num11 * 2.1;
            if (num7 < 0.0) num7 *= 5.0;
            num7 = ((!(num7 > -1.0)) ? -1.0 : ((num7 > 2.0) ? 2.0 : num7));
            num7 += num15 * 0.6 * num7;
        }
        double num16 = -0.3 - num6;
        if (num16 > 0.0) {
            const double num17 = noise1.Noise(
                num3 * 0.16, num4 * 0.16, num5 * 0.16) - 1.0;
            num16 = ((num16 > 1.0) ? 1.0 : num16);
            num16 = (3.0 - num16 - num16) * num16 * num16;
            num6 = -0.3 - num16 * 3.700000047683716 +
                   num16 * num16 * num16 * num16 * num17 * 0.5;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num6, num7, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s007 = simdSet1(0.007);
        const SimdD s05 = simdSet1(0.05);
        const SimdD s04 = simdSet1(0.04);
        SimdD v8 = simdLevelize(simdMul(vx, s007));
        SimdD v9 = simdLevelize(simdMul(vy, s007));
        SimdD v10 = simdLevelize(simdMul(vz, s007));
        const SimdD wx = simdMul(vx, s05);
        const SimdD wy = simdMul(vy, s05);
        const SimdD wz = simdMul(vz, s05);
        v8 = simdAdd(v8, simdMul(simdNoise(noise0, wx, wy, wz), s04));
        v9 = simdAdd(v9, simdMul(simdNoise(noise0, wy, wz, wx), s04));
        v10 = simdAdd(v10, simdMul(simdNoise(noise0, wz, wx, wy), s04));
        const SimdD v11 = simdAbs(simdNoise(noise1, v8, v9, v10));

        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        alignas(32) double a8[kSimdLanes], a9[kSimdLanes], a10[kSimdLanes], a11[kSimdLanes];
        simdStore(sx, vx); simdStore(sy, vy); simdStore(sz, vz);
        simdStore(a8, v8); simdStore(a9, v9); simdStore(a10, v10); simdStore(a11, v11);

        double a12[kSimdLanes], a6[kSimdLanes]{};
        std::size_t l12s[kSimdLanes];
        std::size_t c12 = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double num12 = (0.16 - a11[l]) * 10.0;
            num12 = ((!(num12 > 0.0)) ? 0.0 : ((num12 > 1.0) ? 1.0 : num12));
            num12 *= num12;
            a12[l] = num12;
            if (num12 > 0.0) l12s[c12++] = l;
        }
        if (c12 == kSimdLanes) {
            const SimdD s005 = simdSet1(0.005);
            alignas(32) double r13[kSimdLanes];
            simdStore(r13, simdFbm(noise0, simdMul(vy, s005), simdMul(vz, s005),
                                   simdMul(vx, s005), 4));
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                double num13 = (r13[l] + 0.22) * 5.0;
                num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
                a6[l] -= a12[l] * 1.2 * num13;
            }
        } else {
            for (std::size_t k = 0; k < c12; ++k) {
                const auto l = l12s[k];
                double num13 = (noise0.Noise3DFBM(
                    sy[l] * 0.005, sz[l] * 0.005, sx[l] * 0.005, 4) + 0.22) * 5.0;
                num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
                a6[l] -= a12[l] * 1.2 * num13;
            }
        }

        std::size_t l14s[kSimdLanes];
        std::size_t c14 = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            if (a6[l] >= 0.0) l14s[c14++] = l;
        if (c14 >= 3 || (kSimdLanes == 2 && c14 == 2)) {
            const SimdD s15 = simdSet1(1.5);
            alignas(32) double r14[kSimdLanes];
            simdStore(r14, simdAbs(simdFbm(noise1, simdMul(v8, s15),
                                           simdMul(v9, s15), simdMul(v10, s15), 2)));
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                if (a6[l] >= 0.0) a6[l] += a11[l] * 0.25 + r14[l] * 0.6;
        } else if (c14 == 2) {
            const auto l0 = l14s[0], l1 = l14s[1];
            double r0, r1;
            simdFbm2OctPair(noise1,
                            a8[l0] * 1.5, a9[l0] * 1.5, a10[l0] * 1.5,
                            a8[l1] * 1.5, a9[l1] * 1.5, a10[l1] * 1.5, r0, r1);
            a6[l0] += a11[l0] * 0.25 + std::abs(r0) * 0.6;
            a6[l1] += a11[l1] * 0.25 + std::abs(r1) * 0.6;
        } else if (c14 == 1) {
            const auto l0 = l14s[0];
            const double num14 = std::abs(noise1.Noise3DFBM(
                a8[l0] * 1.5, a9[l0] * 1.5, a10[l0] * 1.5, 2));
            a6[l0] += a11[l0] * 0.25 + num14 * 0.6;
        }

        alignas(32) double r15[kSimdLanes]{};
        if constexpr (GenerateBiomes) {
            const SimdD s06 = simdSet1(0.06);
            simdStore(r15, simdFbm(noise0, simdMul(vz, s06), simdMul(vy, s06),
                                   simdMul(vx, s06), 2));
        }
        std::size_t l16s[kSimdLanes];
        std::size_t c16 = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            a6[l] -= 0.1;
            if (-0.3 - a6[l] > 0.0) l16s[c16++] = l;
        }
        alignas(32) double r17[kSimdLanes]{};
        if (c16 >= 3 || (kSimdLanes == 2 && c16 == 2)) {
            const SimdD s16 = simdSet1(0.16);
            simdStore(r17, simdSub(simdNoise(noise1, simdMul(vx, s16),
                                             simdMul(vy, s16), simdMul(vz, s16)),
                                   simdSet1(1.0)));
        } else if (c16 == 2) {
            const auto l0 = l16s[0], l1 = l16s[1];
            double s0, s1;
            noise1.Noise2x(sx[l0] * 0.16, sy[l0] * 0.16, sz[l0] * 0.16,
                           sx[l1] * 0.16, sy[l1] * 0.16, sz[l1] * 0.16, s0, s1);
            r17[l0] = s0 - 1.0;
            r17[l1] = s1 - 1.0;
        } else if (c16 == 1) {
            const auto l0 = l16s[0];
            r17[l0] = noise1.Noise(sx[l0] * 0.16, sy[l0] * 0.16, sz[l0] * 0.16) - 1.0;
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double num6 = a6[l];
            double num7 = 0.0;
            if constexpr (GenerateBiomes) {
                num7 = a11[l] * 2.1;
                if (num7 < 0.0) num7 *= 5.0;
                num7 = ((!(num7 > -1.0)) ? -1.0 : ((num7 > 2.0) ? 2.0 : num7));
                num7 += r15[l] * 0.6 * num7;
            }
            double num16 = -0.3 - num6;
            if (num16 > 0.0) {
                num16 = ((num16 > 1.0) ? 1.0 : num16);
                num16 = (3.0 - num16 - num16) * num16 * num16;
                num6 = -0.3 - num16 * 3.700000047683716 +
                       num16 * num16 * num16 * num16 * r17[l] * 0.5;
            }
            writeTerrain<GenerateBiomes>(heightData, biomoData, vi[l], radiusD,
                                         num6, num7, 0.2);
        }
    }
#endif
    for (; idx + 1 < count; idx += 2) {
        const int i0 = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const int i1 = indices == nullptr ? static_cast<int>(idx + 1) : indices[idx + 1];
        const auto &v0 = vertices[static_cast<std::size_t>(i0)];
        const auto &v1 = vertices[static_cast<std::size_t>(i1)];
        const double x0 = static_cast<double>(v0.x) * radiusD;
        const double y0 = static_cast<double>(v0.y) * radiusD;
        const double z0 = static_cast<double>(v0.z) * radiusD;
        const double x1 = static_cast<double>(v1.x) * radiusD;
        const double y1 = static_cast<double>(v1.y) * radiusD;
        const double z1 = static_cast<double>(v1.z) * radiusD;
        double a8 = levelize(x0 * 0.007);
        double a9 = levelize(y0 * 0.007);
        double a10 = levelize(z0 * 0.007);
        double b8 = levelize(x1 * 0.007);
        double b9 = levelize(y1 * 0.007);
        double b10 = levelize(z1 * 0.007);
        double w0, w1, w2, w3, wz0, wz1;
        noise0.Noise2x(x0 * 0.05, y0 * 0.05, z0 * 0.05,
                       y0 * 0.05, z0 * 0.05, x0 * 0.05, w0, w1);
        noise0.Noise2x(x1 * 0.05, y1 * 0.05, z1 * 0.05,
                       y1 * 0.05, z1 * 0.05, x1 * 0.05, w2, w3);
        noise0.Noise2x(z0 * 0.05, x0 * 0.05, y0 * 0.05,
                       z1 * 0.05, x1 * 0.05, y1 * 0.05, wz0, wz1);
        a8 += w0 * 0.04;
        a9 += w1 * 0.04;
        a10 += wz0 * 0.04;
        b8 += w2 * 0.04;
        b9 += w3 * 0.04;
        b10 += wz1 * 0.04;
        double n11a, n11b;
        noise1.Noise2x(a8, a9, a10, b8, b9, b10, n11a, n11b);
        finishVertex(i0, x0, y0, z0, a8, a9, a10, std::abs(n11a));
        finishVertex(i1, x1, y1, z1, b8, b9, b10, std::abs(n11b));
    }
    if (idx < count) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num3 = static_cast<double>(vertex.x) * radiusD;
        const double num4 = static_cast<double>(vertex.y) * radiusD;
        const double num5 = static_cast<double>(vertex.z) * radiusD;
        double num8 = levelize(num3 * 0.007);
        double num9 = levelize(num4 * 0.007);
        double num10 = levelize(num5 * 0.007);
        double w0, w1;
        noise0.Noise2x(num3 * 0.05, num4 * 0.05, num5 * 0.05,
                       num4 * 0.05, num5 * 0.05, num3 * 0.05, w0, w1);
        num8 += w0 * 0.04;
        num9 += w1 * 0.04;
        num10 += noise0.Noise(num5 * 0.05, num3 * 0.05, num4 * 0.05) * 0.04;
        const double num11 = std::abs(noise1.Noise(num8, num9, num10));
        finishVertex(i, num3, num4, num5, num8, num9, num10, num11);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval6(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finishVertex = [&](int i, double num3, double num4, double num5,
                            double num8, double num9, double num10,
                            double num11) {
        double num6 = 0.0;
        double num12 = (0.16 - num11) * 10.0;
        num12 = ((!(num12 > 0.0)) ? 0.0 : ((num12 > 1.0) ? 1.0 : num12));
        num12 *= num12;
        if (num12 > 0.0) {
            double num13 = (noise0.Noise3DFBM(
                num4 * 0.005, num5 * 0.005, num3 * 0.005, 4) + 0.22) * 5.0;
            num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
            num6 -= num12 * 1.2 * num13;
        }
        if (num6 >= 0.0) {
            const double num14 = std::abs(noise1.Noise3DFBM(
                num8 * 1.5, num9 * 1.5, num10 * 1.5, 2));
            num6 += num11 * 0.25 + num14 * 0.6;
        }
        num6 -= 0.1;
        double num15 = -0.3 - num6;
        if (num15 > 0.0) {
            num15 = ((num15 > 1.0) ? 1.0 : num15);
            num15 = (3.0 - num15 - num15) * num15 * num15;
            num6 = -0.3 - num15 * 3.700000047683716;
        }
        double f = ((num12 > 0.30000001192092896)
                        ? num12
                        : 0.30000001192092896);
        f = levelize(f, 0.7);
        num6 = ((num6 > -0.800000011920929)
                    ? num6
                    : ((0.0 - f - num11) * 0.8999999761581421));
        num6 = ((num6 > -1.2000000476837158)
                    ? num6
                    : -1.2000000476837158);
        double num7 = 0.0;
        if constexpr (GenerateBiomes) {
            num7 = num6 * num12;
            num7 += num11 * 2.1 + 0.800000011920929;
            if (num7 > 1.7000000476837158 && num7 < 2.0) num7 = 2.0;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num6, num7, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s007 = simdSet1(0.007);
        const SimdD s05 = simdSet1(0.05);
        const SimdD s04 = simdSet1(0.04);
        SimdD v8 = simdLevelize(simdMul(vx, s007));
        SimdD v9 = simdLevelize(simdMul(vy, s007));
        SimdD v10 = simdLevelize(simdMul(vz, s007));
        const SimdD wx = simdMul(vx, s05);
        const SimdD wy = simdMul(vy, s05);
        const SimdD wz = simdMul(vz, s05);
        v8 = simdAdd(v8, simdMul(simdNoise(noise0, wx, wy, wz), s04));
        v9 = simdAdd(v9, simdMul(simdNoise(noise0, wy, wz, wx), s04));
        v10 = simdAdd(v10, simdMul(simdNoise(noise0, wz, wx, wy), s04));
        const SimdD v11 = simdAbs(simdNoise(noise1, v8, v9, v10));

        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        alignas(32) double a8[kSimdLanes], a9[kSimdLanes], a10[kSimdLanes], a11[kSimdLanes];
        simdStore(sx, vx); simdStore(sy, vy); simdStore(sz, vz);
        simdStore(a8, v8); simdStore(a9, v9); simdStore(a10, v10); simdStore(a11, v11);

        double a12[kSimdLanes], a6[kSimdLanes]{};
        std::size_t l12s[kSimdLanes];
        std::size_t c12 = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double num12 = (0.16 - a11[l]) * 10.0;
            num12 = ((!(num12 > 0.0)) ? 0.0 : ((num12 > 1.0) ? 1.0 : num12));
            num12 *= num12;
            a12[l] = num12;
            if (num12 > 0.0) l12s[c12++] = l;
        }
        if (c12 == kSimdLanes) {
            const SimdD s005 = simdSet1(0.005);
            alignas(32) double r13[kSimdLanes];
            simdStore(r13, simdFbm(noise0, simdMul(vy, s005), simdMul(vz, s005),
                                   simdMul(vx, s005), 4));
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                double num13 = (r13[l] + 0.22) * 5.0;
                num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
                a6[l] -= a12[l] * 1.2 * num13;
            }
        } else {
            for (std::size_t k = 0; k < c12; ++k) {
                const auto l = l12s[k];
                double num13 = (noise0.Noise3DFBM(
                    sy[l] * 0.005, sz[l] * 0.005, sx[l] * 0.005, 4) + 0.22) * 5.0;
                num13 = ((!(num13 > 0.0)) ? 0.0 : ((num13 > 1.0) ? 1.0 : num13));
                a6[l] -= a12[l] * 1.2 * num13;
            }
        }
        std::size_t l14s[kSimdLanes];
        std::size_t c14 = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            if (a6[l] >= 0.0) l14s[c14++] = l;
        if (c14 >= 3 || (kSimdLanes == 2 && c14 == 2)) {
            const SimdD s15 = simdSet1(1.5);
            alignas(32) double r14[kSimdLanes];
            simdStore(r14, simdAbs(simdFbm(noise1, simdMul(v8, s15),
                                           simdMul(v9, s15), simdMul(v10, s15), 2)));
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                if (a6[l] >= 0.0) a6[l] += a11[l] * 0.25 + r14[l] * 0.6;
        } else if (c14 == 2) {
            const auto l0 = l14s[0], l1 = l14s[1];
            double r0, r1;
            simdFbm2OctPair(noise1,
                            a8[l0] * 1.5, a9[l0] * 1.5, a10[l0] * 1.5,
                            a8[l1] * 1.5, a9[l1] * 1.5, a10[l1] * 1.5, r0, r1);
            a6[l0] += a11[l0] * 0.25 + std::abs(r0) * 0.6;
            a6[l1] += a11[l1] * 0.25 + std::abs(r1) * 0.6;
        } else if (c14 == 1) {
            const auto l0 = l14s[0];
            const double num14 = std::abs(noise1.Noise3DFBM(
                a8[l0] * 1.5, a9[l0] * 1.5, a10[l0] * 1.5, 2));
            a6[l0] += a11[l0] * 0.25 + num14 * 0.6;
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double num6 = a6[l] - 0.1;
            const double num12 = a12[l];
            const double num11 = a11[l];
            double num15 = -0.3 - num6;
            if (num15 > 0.0) {
                num15 = ((num15 > 1.0) ? 1.0 : num15);
                num15 = (3.0 - num15 - num15) * num15 * num15;
                num6 = -0.3 - num15 * 3.700000047683716;
            }
            double f = ((num12 > 0.30000001192092896)
                            ? num12
                            : 0.30000001192092896);
            f = levelize(f, 0.7);
            num6 = ((num6 > -0.800000011920929)
                        ? num6
                        : ((0.0 - f - num11) * 0.8999999761581421));
            num6 = ((num6 > -1.2000000476837158)
                        ? num6
                        : -1.2000000476837158);
            double num7 = 0.0;
            if constexpr (GenerateBiomes) {
                num7 = num6 * num12;
                num7 += num11 * 2.1 + 0.800000011920929;
                if (num7 > 1.7000000476837158 && num7 < 2.0) num7 = 2.0;
            }
            writeTerrain<GenerateBiomes>(heightData, biomoData, vi[l], radiusD,
                                         num6, num7, 0.2);
        }
    }
#endif
    for (; idx + 1 < count; idx += 2) {
        const int i0 = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const int i1 = indices == nullptr ? static_cast<int>(idx + 1) : indices[idx + 1];
        const auto &v0 = vertices[static_cast<std::size_t>(i0)];
        const auto &v1 = vertices[static_cast<std::size_t>(i1)];
        const double x0 = static_cast<double>(v0.x) * radiusD;
        const double y0 = static_cast<double>(v0.y) * radiusD;
        const double z0 = static_cast<double>(v0.z) * radiusD;
        const double x1 = static_cast<double>(v1.x) * radiusD;
        const double y1 = static_cast<double>(v1.y) * radiusD;
        const double z1 = static_cast<double>(v1.z) * radiusD;
        double a8 = levelize(x0 * 0.007);
        double a9 = levelize(y0 * 0.007);
        double a10 = levelize(z0 * 0.007);
        double b8 = levelize(x1 * 0.007);
        double b9 = levelize(y1 * 0.007);
        double b10 = levelize(z1 * 0.007);
        double w0, w1, w2, w3, wz0, wz1;
        noise0.Noise2x(x0 * 0.05, y0 * 0.05, z0 * 0.05,
                       y0 * 0.05, z0 * 0.05, x0 * 0.05, w0, w1);
        noise0.Noise2x(x1 * 0.05, y1 * 0.05, z1 * 0.05,
                       y1 * 0.05, z1 * 0.05, x1 * 0.05, w2, w3);
        noise0.Noise2x(z0 * 0.05, x0 * 0.05, y0 * 0.05,
                       z1 * 0.05, x1 * 0.05, y1 * 0.05, wz0, wz1);
        a8 += w0 * 0.04;
        a9 += w1 * 0.04;
        a10 += wz0 * 0.04;
        b8 += w2 * 0.04;
        b9 += w3 * 0.04;
        b10 += wz1 * 0.04;
        double n11a, n11b;
        noise1.Noise2x(a8, a9, a10, b8, b9, b10, n11a, n11b);
        finishVertex(i0, x0, y0, z0, a8, a9, a10, std::abs(n11a));
        finishVertex(i1, x1, y1, z1, b8, b9, b10, std::abs(n11b));
    }
    if (idx < count) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num3 = static_cast<double>(vertex.x) * radiusD;
        const double num4 = static_cast<double>(vertex.y) * radiusD;
        const double num5 = static_cast<double>(vertex.z) * radiusD;
        double num8 = levelize(num3 * 0.007);
        double num9 = levelize(num4 * 0.007);
        double num10 = levelize(num5 * 0.007);
        double w0, w1;
        noise0.Noise2x(num3 * 0.05, num4 * 0.05, num5 * 0.05,
                       num4 * 0.05, num5 * 0.05, num3 * 0.05, w0, w1);
        num8 += w0 * 0.04;
        num9 += w1 * 0.04;
        num10 += noise0.Noise(num5 * 0.05, num3 * 0.05, num4 * 0.05) * 0.04;
        const double num11 = std::abs(noise1.Noise(num8, num9, num10));
        finishVertex(i, num3, num4, num5, num8, num9, num10, num11);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval7(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double n0, double n1, double nB) {
        const auto a = n0 * 3.0 - 2.4;
        const auto b = n1 * 3.0 * 0.9 + 0.5;
        const auto b1 = b > 0.0 ? b * 0.5 : b;
        const auto s = a + b1;
        const auto t = s > 0.0 ? s * 0.5 : s * 1.6;
        const auto h = t > 0.0 ? levelize3(t, 0.7) : levelize2(t, 0.5);
        double biome = 0.0;
        if constexpr (GenerateBiomes) {
            const auto bn = nB * 0.6 - 0.3;
            const auto br = t * 2.5 + bn + 0.3;
            biome = br < 1.0 ? br : (br - 1.0) * 0.8 + 1.0;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     h, biome, 0.0);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD xN = simdMul(vx, simdSet1(0.008));
        const SimdD yN = simdMul(vy, simdSet1(0.01));
        const SimdD zN = simdMul(vz, simdSet1(0.01));
        alignas(32) double a0[kSimdLanes], a1[kSimdLanes], aB[kSimdLanes]{};
        simdStore(a0, simdFbm(noise0, xN, yN, zN, 6));
        const SimdD s25 = simdSet1(0.0025);
        simdStore(a1, simdFbm(noise1, simdMul(vx, s25), simdMul(vy, s25),
                              simdMul(vz, s25), 3));
        if constexpr (GenerateBiomes) {
            simdStore(aB, simdFbm(noise1, simdMul(xN, simdSet1(2.5)),
                                  simdMul(yN, simdSet1(8.0)),
                                  simdMul(zN, simdSet1(2.5)), 2));
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], a0[l], a1[l], aB[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto n0 = noise0.Noise3DFBM(px * 0.008, py * 0.01, pz * 0.01, 6);
        const auto n1 = noise1.Noise3DFBM(px * 0.0025, py * 0.0025,
                                          pz * 0.0025, 3);
        double nB = 0.0;
        if constexpr (GenerateBiomes) {
            nB = noise1.Noise3DFBM(px * 0.008 * 2.5, py * 0.01 * 8.0,
                                   pz * 0.01 * 2.5, 2);
        }
        finish(i, n0, n1, nB);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval8(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    const double num = param0;
    const double num2 = param1;
    const double num3 = param2;
    const double modYTerm = param3;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double n0) {
        const float num9 = util::mathfClamp(
            static_cast<float>(
                static_cast<double>(static_cast<float>(n0)) +
                1.0 + modYTerm),
            0.0f, 2.0f);
        float num10;
        if (static_cast<double>(num9) < 1.0) {
            num10 = static_cast<float>(
                1.0 - (static_cast<double>(terrainCurve(num9)) + 1.0) *
                          static_cast<double>(0.5f));
        } else {
            num10 = static_cast<float>(
                2.0 - (static_cast<double>(terrainCurve(static_cast<float>(
                           static_cast<double>(num9) - 1.0))) +
                       1.0) *
                          static_cast<double>(0.5f));
        }
        const double num7 = num10;
        double num8 = 0.0;
        if constexpr (GenerateBiomes) {
            num8 = num10;
            num8 = ((num8 < 1.0) ? (std::max(num8 - 0.2, 0.0) * 1.25) : num8);
            num8 = ((num8 > 1.0) ? std::min(num8 * num8, 2.0) : num8);
            num8 = levelize2(num8);
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num7, num8, 0.1);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        alignas(32) double a0[kSimdLanes];
        simdStore(a0, simdFbm(noise0, simdMul(vx, simdSet1(num)),
                              simdMul(vy, simdSet1(num2)),
                              simdMul(vz, simdSet1(num3)), 6, 0.45, 1.8));
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], a0[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num4 = static_cast<double>(vertex.x) * radiusD;
        const double num5 = static_cast<double>(vertex.y) * radiusD;
        const double num6 = static_cast<double>(vertex.z) * radiusD;
        finish(i, noise0.Noise3DFBM(num4 * num, num5 * num2, num6 * num3, 6, 0.45, 1.8));
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval9(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    const double negModY = 0.0 - modY;
    auto finish = [&](int i, double px, double py, double pz,
                      double n0, double n1, double nDetail) {
        const auto a = n0 * 3.0 - 0.2;
        const auto b = n1 * 3.0 * 0.9 + 0.5;
        const auto b1 = b > 0.0 ? b * 0.5 : b;
        const auto s = a + b1;
        const auto t = s > 0.0 ? s * 0.5 : s * 1.6;
        auto l = t > 0.0 ? levelize3(t, 0.7) : levelize2(t, 0.5);
        l += 0.618;
        l = l > -1.0 ? l * 1.5 : l * 4.0;
        double height = l;
        if (l < negModY) {
            const auto deepBase = noise0.Noise3DFBM(px * 0.01 * modX,
                                                    py * 0.012 * modX,
                                                    pz * 0.01 * modX, 6) *
                                  3.0 - 0.2;
            auto deep = (deepBase + b1 + 5.0) * 0.13;
            deep = std::pow(deep, 6.0) * 24.0 - 24.0;
            const auto blend = std::min(std::abs(l + modY) / 5.0, 1.0);
            height = l * (1.0 - blend) + deep * blend;
        }
        height = height > 0.0 ? height * 0.5 : height;
        double biome = 0.0;
        if constexpr (GenerateBiomes) {
            const auto value = levelize(t + 0.7);
            auto detail = nDetail * 3.0 - 0.2;
            detail = std::max(detail + 1.0, -0.99);
            detail = detail > 0.0 ? detail * 0.25 : detail;
            biome = std::max(value, 0.0);
            const auto biomeBoundary = static_cast<double>(util::mathfClamp01(
                static_cast<float>(biome - 1.0)));
            biome = biome > 1.0 ? biomeBoundary * detail * 1.15 + 1.0 : biome;
            biome = std::min(biome, 2.0);
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biome, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD x01 = simdMul(vx, simdSet1(0.01));
        const SimdD y012 = simdMul(vy, simdSet1(0.012));
        const SimdD z01 = simdMul(vz, simdSet1(0.01));
        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        alignas(32) double a0[kSimdLanes], a1[kSimdLanes], aD[kSimdLanes]{};
        simdStore(sx, vx); simdStore(sy, vy); simdStore(sz, vz);
        simdStore(a0, simdFbm(noise0, simdMul(x01, simdSet1(0.75)),
                              simdMul(y012, simdSet1(0.5)),
                              simdMul(z01, simdSet1(0.75)), 6));
        const SimdD s25 = simdSet1(0.0025);
        simdStore(a1, simdFbm(noise1, simdMul(vx, s25), simdMul(vy, s25),
                              simdMul(vz, s25), 3));
        if constexpr (GenerateBiomes) {
            simdStore(aD, simdFbm(noise1, simdMul(x01, simdSet1(1.5)),
                                  simdMul(y012, simdSet1(2.0)),
                                  simdMul(z01, simdSet1(1.5)), 6));
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], sx[l], sy[l], sz[l], a0[l], a1[l], aD[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto n0 = noise0.Noise3DFBM(px * 0.01 * 0.75,
                                          py * 0.012 * 0.5,
                                          pz * 0.01 * 0.75, 6);
        const auto n1 = noise1.Noise3DFBM(px * 0.0025, py * 0.0025,
                                          pz * 0.0025, 3);
        double nD = 0.0;
        if constexpr (GenerateBiomes) {
            nD = noise1.Noise3DFBM(px * 0.01 * 1.5, py * 0.012 * 2.0,
                                   pz * 0.01 * 1.5, 6);
        }
        finish(i, px, py, pz, n0, n1, nD);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval10(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto computeMaxEllipse = [&](double px, double py, double pz,
                                 double ellipseNoise) {
        const auto ellipseNoiseScale = ellipseNoise * 0.2;
        const auto ellipseDistScale = remap(-1.0, 1.0, 0.2, 5.0, ellipseNoise);
        double maxEllipseHeight = 0.0;
        std::size_t k = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
        const SimdD vPx = simdSet1(px);
        const SimdD vPy = simdSet1(py);
        const SimdD vPz = simdSet1(pz);
        const SimdD vDistScale = simdSet1(ellipseDistScale);
        for (; k + kSimdLanes <= 10; k += kSimdLanes) {
            const SimdD dx = simdSub(simdLoad(ellipseX.data() + k), vPx);
            const SimdD dy = simdSub(simdLoad(ellipseY.data() + k), vPy);
            const SimdD dz = simdSub(simdLoad(ellipseZ.data() + k), vPz);
            const SimdD d0 = simdAdd(
                simdAdd(simdMul(simdMul(simdLoad(ellipseEcc.data() + k), dx), dx),
                        simdMul(dy, dy)),
                simdMul(dz, dz));
            const SimdD dist = simdMul(vDistScale, d0);
            const SimdD r2 = simdLoad(ellipseR2.data() + k);
            const int mask = simdMaskLt(dist, r2);
            if (mask == 0) continue;
            alignas(32) double distArr[kSimdLanes];
            simdStore(distArr, dist);
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                if (!((mask >> l) & 1)) continue;
                const std::size_t kk = k + l;
                const auto edge = 1.0 - static_cast<double>(static_cast<float>(
                    std::sqrt(static_cast<double>(static_cast<float>(
                        distArr[l] / ellipseR2[kk])))));
                const auto inverse = 1.0 - edge;
                auto profile = 1.0 - inverse * inverse * inverse * inverse +
                               ellipseNoiseScale * 2.0;
                if (profile < 0.0) profile = 0.0;
                maxEllipseHeight = customMax(maxEllipseHeight,
                                             ellipseHeight[kk] * profile);
            }
        }
#endif
        for (; k < 10; ++k) {
            const auto dx = ellipseX[k] - px;
            const auto dy = ellipseY[k] - py;
            const auto dz = ellipseZ[k] - pz;
            auto distance = ellipseEcc[k] * dx * dx + dy * dy + dz * dz;
            distance = ellipseDistScale * distance;
            const auto radiusSquared = ellipseR2[k];
            if (!(distance >= radiusSquared)) {
                const auto edge = 1.0 - static_cast<double>(static_cast<float>(
                    std::sqrt(static_cast<double>(static_cast<float>(
                        distance / radiusSquared)))));
                const auto inverse = 1.0 - edge;
                auto profile = 1.0 - inverse * inverse * inverse * inverse +
                               ellipseNoiseScale * 2.0;
                if (profile < 0.0) profile = 0.0;
                maxEllipseHeight = customMax(maxEllipseHeight,
                                             ellipseHeight[k] * profile);
            }
        }
        return maxEllipseHeight;
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s007 = simdSet1(0.007);
        const SimdD s05 = simdSet1(0.05);
        const SimdD s04 = simdSet1(0.04);
        SimdD qx = simdLevelize(simdMul(vx, s007));
        SimdD qy = simdLevelize(simdMul(vy, s007));
        SimdD qz = simdLevelize(simdMul(vz, s007));
        const SimdD wx = simdMul(vx, s05);
        const SimdD wy = simdMul(vy, s05);
        const SimdD wz = simdMul(vz, s05);
        qx = simdAdd(qx, simdMul(simdNoise(noise2, wx, wy, wz), s04));
        qy = simdAdd(qy, simdMul(simdNoise(noise2, wy, wz, wx), s04));
        qz = simdAdd(qz, simdMul(simdNoise(noise2, wz, wx, wy), s04));
        const SimdD vRidge = simdAbs(simdNoise(noise3, qx, qy, qz));

        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes];
        alignas(32) double aQx[kSimdLanes], aQy[kSimdLanes], aQz[kSimdLanes];
        alignas(32) double aRidge[kSimdLanes], aEllNoise[kSimdLanes];
        simdStore(sx, vx); simdStore(sy, vy); simdStore(sz, vz);
        simdStore(aQx, qx); simdStore(aQy, qy); simdStore(aQz, qz);
        simdStore(aRidge, vRidge);

        double aCut[kSimdLanes], aBroad[kSimdLanes]{};
        std::size_t lCuts[kSimdLanes];
        std::size_t cCut = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            auto cut = clamp01((0.16 - aRidge[l]) * 10.0);
            cut *= cut;
            aCut[l] = cut;
            if (cut > 0.0) lCuts[cCut++] = l;
        }
        if (cCut == kSimdLanes) {
            const SimdD s005 = simdSet1(0.005);
            alignas(32) double rBroad[kSimdLanes];
            simdStore(rBroad, simdFbm(noise2, simdMul(vy, s005),
                                      simdMul(vz, s005), simdMul(vx, s005), 4));
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                aBroad[l] = clamp01((rBroad[l] + 0.22) * 5.0);
        } else {
            for (std::size_t k = 0; k < cCut; ++k) {
                const auto l = lCuts[k];
                aBroad[l] = clamp01(
                    (noise2.Noise3DFBM(sy[l] * 0.005, sz[l] * 0.005,
                                       sx[l] * 0.005, 4) + 0.22) * 5.0);
            }
        }

        const SimdD v5 = simdSet1(5.0);
        simdStore(aEllNoise, simdFbm(noise1,
                                     simdMul(simdMul(vx, s007), v5),
                                     simdMul(simdMul(vy, s007), v5),
                                     simdMul(simdMul(vz, s007), v5), 4));

        double aMaxEll[kSimdLanes];
        alignas(32) double wx2[kSimdLanes], wy2[kSimdLanes], wz2[kSimdLanes];
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            aMaxEll[l] = computeMaxEllipse(sx[l], sy[l], sz[l], aEllNoise[l]);
            double px = sx[l], py = sy[l], pz = sz[l];
            px += std::sin(py * 0.15) * 2.0;
            py += std::sin(pz * 0.15) * 2.0;
            pz += std::sin(px * 0.15) * 2.0;
            wx2[l] = px * 0.007;
            wy2[l] = py * 0.007;
            wz2[l] = pz * 0.007;
        }
        const SimdD pvx = simdLoad(wx2);
        const SimdD pvy = simdLoad(wy2);
        const SimdD pvz = simdLoad(wz2);
        const SimdD s06 = simdSet1(0.6);
        const SimdD s6 = simdSet1(6.0);
        alignas(32) double aBaseNoise[kSimdLanes], aDetailNoise[kSimdLanes];
        simdStore(aBaseNoise, simdFbm(noise0, simdMul(pvx, s06),
                                      simdMul(pvy, s06), simdMul(pvz, s06), 4, 0.5, 1.8));
        simdStore(aDetailNoise, simdFbm(noise1, simdMul(pvx, s6),
                                        simdMul(pvy, s6), simdMul(pvz, s6), 5));

        double aBase[kSimdLanes], aDetail[kSimdLanes], aHeight[kSimdLanes], aAtten[kSimdLanes];
        int cFine = 0;
        std::size_t lFine = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            auto base = static_cast<double>(mathfPow(
                static_cast<float>((aBaseNoise[l] + 1.0) * 0.5), 1.3f));
            const auto detail = remap(-1.0, 1.0, -0.1, 0.15, aDetailNoise[l]);
            base = static_cast<double>(static_cast<float>(levelize(levelize4(base))));
            base = std::min(1.0, base);
            if (!(base > 0.8)) {
                if (!(base > 0.4)) {
                    base += detail;
                } else {
                    const auto shift = noise1.Noise3DFBM(
                        wx2[l] * 5.0 * 3.0, wy2[l] * 5.0, wz2[l] * 5.0, 1);
                    const auto detail2 = noise1.Noise3DFBM(
                        wx2[l] * 5.0 * 3.0 + shift * 0.3,
                        wy2[l] * 5.0 + shift * 0.3,
                        wz2[l] * 5.0 + shift * 0.3, 5) * 0.1;
                    base += detail2;
                }
            }
            auto height = base * 2.5 - base * aMaxEll[l];
            height = customMax(height, detail * 2.0);
            const auto attenuation = (2.0 - height) / 2.0;
            if (aCut[l] > 0.0) height -= aCut[l] * 1.2 * aBroad[l] * attenuation;
            aBase[l] = base;
            aDetail[l] = detail;
            aHeight[l] = height;
            aAtten[l] = attenuation;
            if (height >= 0.0) { ++cFine; lFine = l; }
        }
        if (cFine >= 2) {
            const SimdD s15 = simdSet1(1.5);
            alignas(32) double rFine[kSimdLanes];
            simdStore(rFine, simdAbs(simdFbm(noise3, simdMul(qx, s15),
                                             simdMul(qy, s15), simdMul(qz, s15), 2)));
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                if (aHeight[l] >= 0.0)
                    aHeight[l] += (aRidge[l] * 0.25 + rFine[l] * 0.6) * aAtten[l];
        } else if (cFine == 1) {
            const auto fine = std::abs(noise3.Noise3DFBM(
                aQx[lFine] * 1.5, aQy[lFine] * 1.5, aQz[lFine] * 1.5, 2));
            aHeight[lFine] += (aRidge[lFine] * 0.25 + fine * 0.6) * aAtten[lFine];
        }
        alignas(32) double aBioNoise[kSimdLanes]{};
        if constexpr (GenerateBiomes) {
            int cBio = 0;
            std::size_t lBio = 0;
            for (std::size_t l = 0; l < kSimdLanes; ++l)
                if (aBase[l] < 0.4) { ++cBio; lBio = l; }
            if (cBio >= 2) {
                const SimdD v2 = simdSet1(2.0);
                const SimdD v100 = simdSet1(100.0);
                simdStore(aBioNoise, simdFbm(noise0,
                                             simdAdd(simdMul(pvx, v2), v100),
                                             simdAdd(simdMul(pvy, v2), v100),
                                             simdAdd(simdMul(pvz, v2), v100), 5));
            } else if (cBio == 1) {
                aBioNoise[lBio] = noise0.Noise3DFBM(
                    wx2[lBio] * 2.0 + 100.0, wy2[lBio] * 2.0 + 100.0,
                    wz2[lBio] * 2.0 + 100.0, 5);
            }
        }
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            const double height = aHeight[l] - 0.1;
            double biome = 0.0;
            if constexpr (GenerateBiomes) {
                biome = std::abs(customMax(height, -1.0));
                if (aBase[l] < 0.4)
                    biome += remap(-1.0, 1.0, -0.2, 0.2, aBioNoise[l]);
            }
            writeTerrain<GenerateBiomes>(heightData, biomoData, vi[l], radiusD,
                                         height, biome, 0.1);
        }
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        auto px = static_cast<double>(vertex.x) * radiusD;
        auto py = static_cast<double>(vertex.y) * radiusD;
        auto pz = static_cast<double>(vertex.z) * radiusD;
        auto qx = levelize(px * 0.007);
        auto qy = levelize(py * 0.007);
        auto qz = levelize(pz * 0.007);
        double w0, w1;
        noise2.Noise2x(px * 0.05, py * 0.05, pz * 0.05,
                       py * 0.05, pz * 0.05, px * 0.05, w0, w1);
        qx += w0 * 0.04;
        qy += w1 * 0.04;
        qz += noise2.Noise(pz * 0.05, px * 0.05, py * 0.05) * 0.04;
        const auto ridge = std::abs(noise3.Noise(qx, qy, qz));
        auto cut = clamp01((0.16 - ridge) * 10.0);
        cut *= cut;
        double broad = 0.0;
        if (cut > 0.0) {
            broad = clamp01((noise2.Noise3DFBM(py * 0.005, pz * 0.005,
                                               px * 0.005, 4) +
                             0.22) *
                            5.0);
        }
        const auto ellipseNoise = noise1.Noise3DFBM(px * 0.007 * 5.0,
                                                    py * 0.007 * 5.0,
                                                    pz * 0.007 * 5.0, 4);
        const double maxEllipseHeight = computeMaxEllipse(px, py, pz, ellipseNoise);
        px += std::sin(py * 0.15) * 2.0;
        py += std::sin(pz * 0.15) * 2.0;
        pz += std::sin(px * 0.15) * 2.0;
        px *= 0.007;
        py *= 0.007;
        pz *= 0.007;
        auto base = static_cast<double>(mathfPow(
            static_cast<float>((noise0.Noise3DFBM(px * 0.6, py * 0.6,
                                                  pz * 0.6, 4, 0.5, 1.8) +
                                1.0) *
                               0.5),
            1.3f));
        const auto detail = remap(-1.0, 1.0, -0.1, 0.15,
                                  noise1.Noise3DFBM(px * 6.0, py * 6.0,
                                                    pz * 6.0, 5));
        base = static_cast<double>(static_cast<float>(levelize(levelize4(base))));
        base = std::min(1.0, base);
        if (!(base > 0.8)) {
            if (!(base > 0.4)) {
                base += detail;
            } else {
                const auto shift = noise1.Noise3DFBM(px * 5.0 * 3.0, py * 5.0,
                                                     pz * 5.0, 1);
                const auto detail2 = noise1.Noise3DFBM(
                    px * 5.0 * 3.0 + shift * 0.3,
                    py * 5.0 + shift * 0.3,
                    pz * 5.0 + shift * 0.3, 5) * 0.1;
                base += detail2;
            }
        }
        auto height = base * 2.5 - base * maxEllipseHeight;
        height = customMax(height, detail * 2.0);
        const auto attenuation = (2.0 - height) / 2.0;
        if (cut > 0.0) height -= cut * 1.2 * broad * attenuation;
        if (height >= 0.0) {
            const auto fine = std::abs(noise3.Noise3DFBM(qx * 1.5, qy * 1.5,
                                                         qz * 1.5, 2));
            height += (ridge * 0.25 + fine * 0.6) * attenuation;
        }
        height -= 0.1;
        double biome = 0.0;
        if constexpr (GenerateBiomes) {
            biome = std::abs(customMax(height, -1.0));
            if (base < 0.4)
                biome += remap(-1.0, 1.0, -0.2, 0.2,
                               noise0.Noise3DFBM(px * 2.0 + 100.0,
                                                 py * 2.0 + 100.0,
                                                 pz * 2.0 + 100.0, 5));
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biome, 0.1);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval11(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    const auto mx = param0;
    const auto my = param1;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double low, double n0, double x2Raw) {
        auto x = n0 * 0.95 + low * 0.05;
        x = remap(-1.0, 1.0, 0.0, 1.0, x);
        x = std::pow(x, modY);
        x += 1.0;
        x = levelize2(x);
        auto x2 = remap(-1.0, 1.0, 0.0, 1.0, x2Raw);
        x2 = std::pow(x2, 0.65);
        const auto biome = levelize3(x2) * x;
        auto height = (biome - 0.4) * 0.9;
        height = std::max(-0.3, height);
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biome, 0.0);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s007 = simdSet1(0.007);
        const SimdD x7 = simdMul(vx, s007);
        const SimdD y7 = simdMul(vy, s007);
        const SimdD z7 = simdMul(vz, s007);
        alignas(32) double aLow[kSimdLanes], aN0[kSimdLanes], aX2[kSimdLanes];
        simdStore(aLow, simdFbm(noise1, simdMul(x7, simdSet1(4.0)),
                                simdMul(y7, simdSet1(8.0)),
                                simdMul(z7, simdSet1(4.0)), 3));
        simdStore(aN0, simdFbm(noise0, simdMul(x7, simdSet1(0.6)),
                               simdMul(simdMul(y7, simdSet1(1.5)), simdSet1(2.5)),
                               simdMul(z7, simdSet1(0.6)), 6, 0.45, 1.8));
        simdStore(aX2, simdFbm(noise2, simdMul(vx, simdSet1(mx)),
                               simdMul(vy, simdSet1(my)),
                               simdMul(vz, simdSet1(mx)), 5, 0.55));
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], aLow[l], aN0[l], aX2[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto low = noise1.Noise3DFBM(px * 0.007 * 4.0,
                                           py * 0.007 * 8.0,
                                           pz * 0.007 * 4.0, 3);
        const auto n0 = noise0.Noise3DFBM(px * 0.007 * 0.6,
                                          py * 0.007 * 1.5 * 2.5,
                                          pz * 0.007 * 0.6, 6, 0.45, 1.8);
        const auto x2 = noise2.Noise3DFBM(px * mx, py * my, pz * mx, 5, 0.55);
        finish(i, low, n0, x2);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval12(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    const auto scale = param0;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double vyRaw, double ridge, double fbmInit) {
        const auto latitude = std::abs(std::asin(vyRaw)) *
                              2.0 / 3.14159265358979323846;
        auto fbm = fbmInit;
        fbm *= ridge + fbm;
        fbm = 0.2 + 8.0 * fbm * ridge;
        auto value = fbm + 0.5;
        value = remap(-8.0, 8.0, 0.0, 1.0, value);
        value = clamp01(value);
        value += 0.5;
        value = std::pow(value, 1.5);
        value -= curveEvaluate(static_cast<double>(
            static_cast<float>(latitude * 0.9)));
        const auto biomeRaw = value * 2.0;
        const auto height = clampDouble(biomeRaw, 0.0, 2.0) * 1.1 - 0.2;
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biomeRaw, 0.0);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        alignas(32) double rx[kSimdLanes], ry[kSimdLanes], rz[kSimdLanes];
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            const int i = indices == nullptr ? static_cast<int>(idx + l) : indices[idx + l];
            vi[l] = i;
            const auto &v = vertices[static_cast<std::size_t>(i)];
            rx[l] = static_cast<double>(v.x);
            ry[l] = static_cast<double>(v.y);
            rz[l] = static_cast<double>(v.z);
        }
        const SimdD vScale = simdSet1(scale);
        const SimdD sx = simdMul(simdLoad(rx), vScale);
        const SimdD sy = simdMul(
            simdMul(simdMul(simdLoad(ry), simdSet1(2.5)), simdSet1(modY)), vScale);
        const SimdD sz = simdMul(simdLoad(rz), vScale);
        const SimdD warp = simdMul(simdFbm(noise1, sx, sy, sz, 3, 0.4), simdSet1(0.2));
        SimdD vRidge, vFbm;
        simdRidgedAndFbm(noise0, sx, simdSub(sy, warp), sz,
                         6, 0.7, 0.8, 0.6, 0.7, 2.0, vRidge, vFbm);
        alignas(32) double aRidge[kSimdLanes], aFbm[kSimdLanes];
        simdStore(aRidge, vRidge);
        simdStore(aFbm, vFbm);
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], ry[l], aRidge[l], aFbm[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x);
        const auto py = static_cast<double>(vertex.y) * 2.5 * modY;
        const auto pz = static_cast<double>(vertex.z);
        const auto sx = px * scale;
        const auto sy = py * scale;
        const auto sz = pz * scale;
        const auto warp = noise1.Noise3DFBM(sx, sy, sz, 3, 0.4) * 0.2;
        const auto [ridge, fbmInit] = noise0.RidgedAndFBM3D(
            sx, sy - warp, sz, 6, 0.7, 0.8, 0.6, 0.7, 2.0);
        finish(i, static_cast<double>(vertex.y), ridge, fbmInit);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval13(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    const auto scale = param0;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finish = [&](int i, double n0) {
        auto value = remap(-1.0, 1.0, 0.0, 1.0, n0);
        value = std::pow(value, modY) * 3.0625;
        value = remap(0.0, 2.0, 0.0, 4.0, value);
        if (value < 1.0) value = std::pow(value, 2.0);
        value -= 0.2;
        auto biome = std::min(value, 4.0);
        if (biome > 2.0) {
            if (!(biome > 3.0))
                biome = 2.0 - 1.0 * (biome - 2.0);
            else if (!(biome > 3.5))
                biome = 1.0;
            else
                biome = 1.0 + 2.0 * (biome - 3.5);
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     biome, biome, 0.1);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s = simdSet1(scale);
        alignas(32) double a0[kSimdLanes];
        simdStore(a0, simdFbm(noise0, simdMul(vx, s), simdMul(vy, s),
                              simdMul(vz, s), 6));
        for (std::size_t l = 0; l < kSimdLanes; ++l)
            finish(vi[l], a0[l]);
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        finish(i, noise0.Noise3DFBM(px * scale, py * scale, pz * scale, 6));
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval14(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    constexpr double xScale = 0.007;
    constexpr double yScale = 0.007;
    constexpr double zScale = 0.007;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    auto finishFromTerrain = [&](int i, double x, double y, double z,
                                 double height, double base, double detail,
                                 double fine, double shape) {
        auto rawHeight = base * 2.0 + 0.92;
        const auto detailShape = detail * static_cast<double>(
            std::abs(static_cast<float>(shape) + 0.5f));
        rawHeight += static_cast<double>(util::mathfClamp01(
            static_cast<float>(detailShape - 0.35) * 1.0f));
        if (rawHeight < 0.0) rawHeight = 0.0;
        auto levelHeight = levelize2(rawHeight);
        if (levelHeight > 0.0) {
            levelHeight = levelize4(levelHeight);
        }
        const auto terrainHeight =
            (!(levelHeight > 0.0))
                ? static_cast<double>(mathfLerp(
                      -4.0f, 0.0f, static_cast<float>(static_cast<double>(static_cast<float>(levelHeight)) + static_cast<double>(1.0f))))
                : (!(levelHeight > 1.0))
                      ? static_cast<double>(mathfLerp(
                            0.0f, 0.3f, static_cast<float>(levelHeight))) +
                            fine * 0.1
                      : (levelHeight > 2.0)
                            ? static_cast<double>(mathfLerp(
                                  1.4f, 2.7f,
                                  static_cast<float>(static_cast<double>(static_cast<float>(levelHeight)) - static_cast<double>(2.0f)))) +
                                  fine * 0.12
                            : static_cast<double>(mathfLerp(
                                  0.3f, 1.4f,
                                  static_cast<float>(static_cast<double>(static_cast<float>(levelHeight)) - static_cast<double>(1.0f)))) +
                                  fine * 0.12;
        if (height >= 0.0) height = terrainHeight;
        height -= 0.1;
        double biome = 0.0;
        if constexpr (GenerateBiomes) {
            if (rawHeight < 0.0) rawHeight *= 2.0;
            if (rawHeight < 1.0) rawHeight = levelize(rawHeight);
            biome = static_cast<double>(std::abs(static_cast<float>(rawHeight)));
            auto blend = static_cast<double>(util::mathfClamp01(
                static_cast<float>((0.0 - height + 2.0) / 2.5)));
            blend = std::pow(blend, 10.0);
            biome = (1.0 - blend) * biome + blend * 2.0;
            biome = (!(biome > 0.0)) ? 0.0
                                     : ((biome > 2.0) ? 2.0 : biome);
            biome += ((biome > 1.8) ? ((0.0 - fine) * 0.8)
                                    : (fine * 0.2)) *
                     (1.0 - blend);
        }
        auto depression = -0.3 - height;
        if (depression > 0.0) {
            const auto depressionNoise =
                noise1.Noise(x * 0.16, y * 0.16, z * 0.16) - 1.0;
            depression = (depression > 1.0) ? 1.0 : depression;
            depression = (3.0 - depression - depression) * depression *
                         depression;
            height = -0.3 - depression * 10.0 + depression * depression *
                     depression * depression * depressionNoise * 0.5;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biome, 0.2);
    };
    std::size_t idx = 0;
#if defined(DSP_HAS_TERRAIN_SIMD)
    for (; idx + kSimdLanes <= count; idx += kSimdLanes) {
        int vi[kSimdLanes];
        SimdD vx, vy, vz;
        loadScaledVerts(vertices, indices, idx, radiusD, vi, vx, vy, vz);
        const SimdD s007 = simdSet1(0.007);
        const SimdD s2 = simdSet1(2.0);
        const SimdD s05 = simdSet1(0.05);
        const SimdD s04 = simdSet1(0.04);
        SimdD lx = simdLevelize(simdDiv(simdMul(vx, s007), s2));
        SimdD ly = simdLevelize(simdDiv(simdMul(vy, s007), s2));
        SimdD lz = simdLevelize(simdDiv(simdMul(vz, s007), s2));
        const SimdD wx = simdMul(vx, s05);
        const SimdD wy = simdMul(vy, s05);
        const SimdD wz = simdMul(vz, s05);
        lx = simdAdd(lx, simdMul(simdNoise(noise2, wx, wy, wz), s04));
        ly = simdAdd(ly, simdMul(simdNoise(noise2, wy, wz, wx), s04));
        lz = simdAdd(lz, simdMul(simdNoise(noise2, wz, wx, wy), s04));
        const SimdD vLavaN = simdAbs(simdNoise(noise3, lx, ly, lz));

        alignas(32) double sx[kSimdLanes], sy[kSimdLanes], sz[kSimdLanes], aLavaN[kSimdLanes];
        simdStore(sx, vx); simdStore(sy, vy); simdStore(sz, vz);
        simdStore(aLavaN, vLavaN);

        double aLava[kSimdLanes], aHeight[kSimdLanes]{};
        std::size_t lLavas[kSimdLanes];
        std::size_t cLava = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            auto lava = (0.12 - aLavaN[l]) * 10.0;
            lava = (!(lava > 0.0)) ? 0.0 : ((lava > 1.0) ? 1.0 : lava);
            lava *= lava;
            aLava[l] = lava;
            if (lava > 0.0) lLavas[cLava++] = l;
        }
        if (cLava == kSimdLanes) {
            const SimdD s005 = simdSet1(0.005);
            alignas(32) double rBroad[kSimdLanes];
            simdStore(rBroad, simdFbm(noise2, simdMul(vy, s005),
                                      simdMul(vz, s005), simdMul(vx, s005), 4));
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                auto broad = (rBroad[l] + 0.22) * 5.0;
                broad = (!(broad > 0.0)) ? 0.0 : ((broad > 1.0) ? 1.0 : broad);
                aHeight[l] -= aLava[l] * 1.2 * broad;
            }
        } else {
            for (std::size_t k = 0; k < cLava; ++k) {
                const auto l = lLavas[k];
                auto broad = (noise2.Noise3DFBM(sy[l] * 0.005, sz[l] * 0.005,
                                                sx[l] * 0.005, 4) + 0.22) * 5.0;
                broad = (!(broad > 0.0)) ? 0.0 : ((broad > 1.0) ? 1.0 : broad);
                aHeight[l] -= aLava[l] * 1.2 * broad;
            }
        }

        int needTerrain = 0;
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            if (GenerateBiomes || aHeight[l] >= 0.0) ++needTerrain;
        }
        alignas(32) double wx2[kSimdLanes], wy2[kSimdLanes], wz2[kSimdLanes];
        for (std::size_t l = 0; l < kSimdLanes; ++l) {
            double x = sx[l], y = sy[l], z = sz[l];
            x += std::sin(y * 0.15) * 3.0;
            y += std::sin(z * 0.15) * 3.0;
            z += std::sin(x * 0.15) * 3.0;
            wx2[l] = x; wy2[l] = y; wz2[l] = z;
        }
        if (GenerateBiomes || needTerrain >= 2) {
            const SimdD xN = simdMul(simdLoad(wx2), simdSet1(xScale));
            const SimdD yN = simdMul(simdLoad(wy2), simdSet1(yScale));
            const SimdD zN = simdMul(simdLoad(wz2), simdSet1(zScale));
            alignas(32) double aBase[kSimdLanes], aDet[kSimdLanes], aFine[kSimdLanes], aShape[kSimdLanes];
            simdStore(aBase, simdFbm(noise0, xN, simdMul(yN, simdSet1(1.1)), zN, 6, 0.5, 1.8));
            simdStore(aDet, simdMul(
                simdFbm(noise1,
                        simdAdd(simdMul(xN, simdSet1(1.3)), simdSet1(0.5)),
                        simdAdd(simdMul(yN, simdSet1(2.8)), simdSet1(0.2)),
                        simdAdd(simdMul(zN, simdSet1(1.3)), simdSet1(0.7)), 3),
                s2));
            simdStore(aFine, simdMul(
                simdFbm(noise1, simdMul(xN, simdSet1(6.0)),
                        simdMul(yN, simdSet1(12.0)),
                        simdMul(zN, simdSet1(6.0)), 2),
                s2));
            const SimdD s08 = simdSet1(0.8);
            simdStore(aShape, simdMul(
                simdFbm(noise1, simdMul(xN, s08), simdMul(yN, s08),
                        simdMul(zN, s08), 2),
                s2));
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                if constexpr (!GenerateBiomes) {
                    if (aHeight[l] < 0.0) {
                        double height = aHeight[l] - 0.1;
                        auto depression = -0.3 - height;
                        if (depression > 0.0) {
                            const auto depressionNoise =
                                noise1.Noise(wx2[l] * 0.16, wy2[l] * 0.16, wz2[l] * 0.16) - 1.0;
                            depression = (depression > 1.0) ? 1.0 : depression;
                            depression = (3.0 - depression - depression) * depression * depression;
                            height = -0.3 - depression * 10.0 + depression * depression *
                                     depression * depression * depressionNoise * 0.5;
                        }
                        writeTerrain<false>(heightData, biomoData, vi[l], radiusD,
                                            height, 0.0, 0.2);
                        continue;
                    }
                }
                finishFromTerrain(vi[l], wx2[l], wy2[l], wz2[l], aHeight[l],
                                  aBase[l], aDet[l], aFine[l], aShape[l]);
            }
        } else {
            for (std::size_t l = 0; l < kSimdLanes; ++l) {
                if (aHeight[l] < 0.0) {
                    double height = aHeight[l] - 0.1;
                    auto depression = -0.3 - height;
                    if (depression > 0.0) {
                        const auto depressionNoise =
                            noise1.Noise(wx2[l] * 0.16, wy2[l] * 0.16, wz2[l] * 0.16) - 1.0;
                        depression = (depression > 1.0) ? 1.0 : depression;
                        depression = (3.0 - depression - depression) * depression * depression;
                        height = -0.3 - depression * 10.0 + depression * depression *
                                 depression * depression * depressionNoise * 0.5;
                    }
                    writeTerrain<false>(heightData, biomoData, vi[l], radiusD,
                                        height, 0.0, 0.2);
                } else {
                    const double x = wx2[l], y = wy2[l], z = wz2[l];
                    const auto base = noise0.Noise3DFBM(
                        x * xScale * 1.0, y * yScale * 1.1, z * zScale * 1.0,
                        6, 0.5, 1.8);
                    const auto detail = noise1.Noise3DFBM(
                        x * xScale * 1.3 + 0.5, y * yScale * 2.8 + 0.2,
                        z * zScale * 1.3 + 0.7, 3) * 2.0;
                    const auto fine = noise1.Noise3DFBM(
                        x * xScale * 6.0, y * yScale * 12.0,
                        z * zScale * 6.0, 2) * 2.0;
                    const auto shape = noise1.Noise3DFBM(
                        x * xScale * 0.8, y * yScale * 0.8,
                        z * zScale * 0.8, 2) * 2.0;
                    finishFromTerrain(vi[l], x, y, z, aHeight[l], base, detail, fine, shape);
                }
            }
        }
    }
#endif
    for (; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        auto x = static_cast<double>(vertex.x) * radiusD;
        auto y = static_cast<double>(vertex.y) * radiusD;
        auto z = static_cast<double>(vertex.z) * radiusD;
        auto levelX = levelize(x * 0.007 / 2.0);
        auto levelY = levelize(y * 0.007 / 2.0);
        auto levelZ = levelize(z * 0.007 / 2.0);
        double w0, w1;
        noise2.Noise2x(x * 0.05, y * 0.05, z * 0.05,
                       y * 0.05, z * 0.05, x * 0.05, w0, w1);
        levelX += w0 * 0.04;
        levelY += w1 * 0.04;
        levelZ += noise2.Noise(z * 0.05, x * 0.05, y * 0.05) * 0.04;
        const auto lavaNoise = std::abs(noise3.Noise(levelX, levelY, levelZ));
        auto lava = (0.12 - lavaNoise) * 10.0;
        lava = (!(lava > 0.0)) ? 0.0 : ((lava > 1.0) ? 1.0 : lava);
        lava *= lava;
        double height = 0.0;
        if (lava > 0.0) {
            auto broad = (noise2.Noise3DFBM(y * 0.005, z * 0.005,
                                            x * 0.005, 4) +
                          0.22) *
                         5.0;
            broad = (!(broad > 0.0)) ? 0.0 : ((broad > 1.0) ? 1.0 : broad);
            height -= lava * 1.2 * broad;
        }
        if constexpr (!GenerateBiomes) {
            if (height < 0.0) {
                height -= 0.1;
                auto depression = -0.3 - height;
                if (depression > 0.0) {
                    x += std::sin(y * 0.15) * 3.0;
                    y += std::sin(z * 0.15) * 3.0;
                    z += std::sin(x * 0.15) * 3.0;
                    const auto depressionNoise =
                        noise1.Noise(x * 0.16, y * 0.16, z * 0.16) - 1.0;
                    depression = (depression > 1.0) ? 1.0 : depression;
                    depression = (3.0 - depression - depression) * depression *
                                 depression;
                    height = -0.3 - depression * 10.0 + depression * depression *
                             depression * depression * depressionNoise * 0.5;
                }
                writeTerrain<false>(heightData, biomoData, i, radiusD,
                                    height, 0.0, 0.2);
                continue;
            }
        }
        x += std::sin(y * 0.15) * 3.0;
        y += std::sin(z * 0.15) * 3.0;
        z += std::sin(x * 0.15) * 3.0;
        const auto base = noise0.Noise3DFBM(
            x * xScale * 1.0, y * yScale * 1.1, z * zScale * 1.0,
            6, 0.5, 1.8);
        const auto detail = noise1.Noise3DFBM(
            x * xScale * 1.3 + 0.5, y * yScale * 2.8 + 0.2,
            z * zScale * 1.3 + 0.7, 3) * 2.0;
        const auto fine = noise1.Noise3DFBM(
            x * xScale * 6.0, y * yScale * 12.0,
            z * zScale * 6.0, 2) * 2.0;
        const auto shape = noise1.Noise3DFBM(
            x * xScale * 0.8, y * yScale * 0.8,
            z * zScale * 0.8, 2) * 2.0;
        finishFromTerrain(i, x, y, z, height, base, detail, fine, shape);
    }
}

TerrainGenerationResult dispatchTerrain(int algorithmId,
                                        PlanetAlgorithmContext &context,
                                        double modX,
                                        double modY) {
    TerrainEvaluator evaluator;
    const auto initResult = evaluator.init(
        algorithmId, context.seed, context.radius, modX, modY,
        context.generateBiomes);
    if (initResult != TerrainGenerationResult::Generated) return initResult;
    evaluator.evaluate(context.data, context.generateBiomes,
                       context.indices, context.indexCount);
    return TerrainGenerationResult::Generated;
}

}
