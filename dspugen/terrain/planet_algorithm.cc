#include "planet_algorithm.hh"

#include "../util/dotnet35random.hh"
#include "../util/maths.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace dspugen::terrain {

namespace {

inline double fastFloorDouble(double value) {
    if (value >= -2147483648.0 && value < 2147483648.0) {
        const int i = static_cast<int>(value);
        const int adjust = (value < static_cast<double>(i)) ? 1 : 0;
        return static_cast<double>(i - adjust);
    }
    return std::floor(value);
}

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
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num12 = static_cast<double>(vertex.x) * radiusD;
        const double num13 = static_cast<double>(vertex.y) * radiusD;
        const double num14 = static_cast<double>(vertex.z) * radiusD;
        const double num17 = noise0.Noise3DFBM(
            num12 * num, num13 * num2, num14 * num3, 6) * num4 + num5;
        const double num18 = noise1.Noise3DFBM(
            num12 * 0.0025, num13 * 0.0025, num14 * 0.0025, 3) *
            num4 * num6 + num7;
        const double num19 = ((num18 > 0.0) ? (num18 * 0.5) : num18);
        const double num20 = num17 + num19;
        const double num21 = ((num20 > 0.0) ? (num20 * 0.5) : (num20 * 1.6));
        const double num15 = ((num21 > 0.0) ? levelize3(num21, 0.7)
                                            : levelize2(num21, 0.5));
        double num16 = 0.0;
        if constexpr (GenerateBiomes) {
            const double num23 = noise1.Noise3DFBM(
                num12 * num * 2.5, num13 * num2 * 8.0,
                num14 * num3 * 2.5, 2) * 0.6 - 0.3;
            const double num24 = num21 * num8 + num23 + num9;
            num16 = ((num24 < 1.0) ? num24
                                   : ((num24 - 1.0) * 0.8 + 1.0));
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num15, num16, 0.2);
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
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num8 = static_cast<double>(vertex.x) * radiusD;
        const double num9 = static_cast<double>(vertex.y) * radiusD;
        const double num10 = static_cast<double>(vertex.z) * radiusD;
        const double num14 = noise0.Noise3DFBM(
            num8 * num, num9 * num2, num10 * num3, 6, 0.45, 1.8);
        const double value = num14 * num4 + num4 * 0.4;
        const double num16 = 0.6 / (std::abs(value) + 0.6) - 0.25;
        const double num17 = ((num16 < 0.0) ? (num16 * 0.3) : num16);
        double num13 = 0.0;
        if constexpr (GenerateBiomes) {
            const double num11 = static_cast<double>(vertex.y);
            const double num15 = noise1.Noise3DFBM(
                num8 * num * 2.0, num9 * num2 * 2.0,
                num10 * num3 * 2.0, 3);
            const double num18 = std::pow(std::abs(num11 * 1.01), 3.0) * 1.0;
            const double num19 = ((num15 < 0.0) ? 0.0 : num15);
            const double num20 = ((num18 > 1.0) ? 1.0 : num18);
            num13 = num17 * 1.5 + num19 * 1.0 + num20;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     num17, num13, 0.1);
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
    for (std::size_t idx = 0; idx < count; ++idx) {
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
        // abs(float(num14) + 0.5f) is always >= 0, so when num12 <= 0.0,
        // num16 <= 0.0 and clamp01(num16 - 0.35) is always 0.0f.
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
        // num13 is read only when num17 > 0.0 or when generating biomes.
        double num13 = 0.0;
        if (GenerateBiomes || num17 > 0.0) {
            num13 = noise1.Noise3DFBM(
                num6 * num * 6.0, num7 * num2 * 12.0,
                num8 * num3 * 6.0, 2) * 2.0;
            num13 = lerpUnclamped(num13, num13 * 0.1, modX);
        }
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
    for (std::size_t idx = 0; idx < count; ++idx) {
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
        const double num14 = num12 * 1.5;
        const double num15 = num13 * 0.2;
        const double num16 = num14 * 0.08 + num15 * 2.0;
        double num17 = 0.0;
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
        // num13 is clamped to [0, 1] and multiplied by num12, so when num12 == 0
        // it contributes exactly 0 and can be skipped (saves 4 octaves).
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
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto a = noise0.Noise3DFBM(px * 0.008, py * 0.01, pz * 0.01, 6) *
                       3.0 - 2.4;
        const auto b = noise1.Noise3DFBM(px * 0.0025, py * 0.0025,
                                         pz * 0.0025, 3) * 3.0 * 0.9 + 0.5;
        const auto b1 = b > 0.0 ? b * 0.5 : b;
        const auto s = a + b1;
        const auto t = s > 0.0 ? s * 0.5 : s * 1.6;
        const auto h = t > 0.0 ? levelize3(t, 0.7) : levelize2(t, 0.5);
        double biome = 0.0;
        if constexpr (GenerateBiomes) {
            const auto bn = noise1.Noise3DFBM(px * 0.008 * 2.5,
                                              py * 0.01 * 8.0,
                                              pz * 0.01 * 2.5, 2) * 0.6 - 0.3;
            const auto br = t * 2.5 + bn + 0.3;
            biome = br < 1.0 ? br : (br - 1.0) * 0.8 + 1.0;
        }
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     h, biome, 0.0);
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
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const double num4 = static_cast<double>(vertex.x) * radiusD;
        const double num5 = static_cast<double>(vertex.y) * radiusD;
        const double num6 = static_cast<double>(vertex.z) * radiusD;
        // One managed statement: the sum is evaluated in double and rounded
        // once, where Mathf.Clamp takes its float32 argument.
        const float num9 = util::mathfClamp(
            static_cast<float>(
                static_cast<double>(static_cast<float>(noise0.Noise3DFBM(
                    num4 * num, num5 * num2, num6 * num3, 6, 0.45, 1.8))) +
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
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval9(PlanetRawData &data, const int *indices,
                             std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    const double negModY = 0.0 - modY;
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto a = noise0.Noise3DFBM(px * 0.01 * 0.75,
                                         py * 0.012 * 0.5,
                                         pz * 0.01 * 0.75, 6) * 3.0 - 0.2;
        const auto b = noise1.Noise3DFBM(px * 0.0025, py * 0.0025,
                                         pz * 0.0025, 3) * 3.0 * 0.9 + 0.5;
        const auto b1 = b > 0.0 ? b * 0.5 : b;
        const auto s = a + b1;
        const auto t = s > 0.0 ? s * 0.5 : s * 1.6;
        auto l = t > 0.0 ? levelize3(t, 0.7) : levelize2(t, 0.5);
        l += 0.618;
        l = l > -1.0 ? l * 1.5 : l * 4.0;
        // deepNoise in the managed code is identical to b/b1, and blend is 0
        // whenever l >= -modY (which holds for nearly every vertex), so deepBase
        // and pow(deep, 6) only need to run when l < -modY.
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
            auto detail = noise1.Noise3DFBM(px * 0.01 * 1.5,
                                            py * 0.012 * 2.0,
                                            pz * 0.01 * 1.5, 6) * 3.0 - 0.2;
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
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval10(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    for (std::size_t idx = 0; idx < count; ++idx) {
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
        const auto ellipseNoiseScale = ellipseNoise * 0.2;
        const auto ellipseDistScale = remap(-1.0, 1.0, 0.2, 5.0, ellipseNoise);
        double maxEllipseHeight = 0.0;
        for (std::size_t k = 0; k < 10; ++k) {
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
        // Reference: f = (float)Maths.Levelize(Maths.Levelize4(f));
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
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        const auto low = noise1.Noise3DFBM(px * 0.007 * 4.0,
                                           py * 0.007 * 8.0,
                                           pz * 0.007 * 4.0, 3);
        auto x = noise0.Noise3DFBM(px * 0.007 * 0.6,
                                   py * 0.007 * 1.5 * 2.5,
                                   pz * 0.007 * 0.6, 6, 0.45, 1.8) * 0.95 +
                 low * 0.05;
        x = remap(-1.0, 1.0, 0.0, 1.0, x);
        x = std::pow(x, modY);
        x += 1.0;
        x = levelize2(x);
        auto x2 = noise2.Noise3DFBM(px * mx, py * my, pz * mx, 5, 0.55);
        x2 = remap(-1.0, 1.0, 0.0, 1.0, x2);
        x2 = std::pow(x2, 0.65);
        const auto biome = levelize3(x2) * x;
        auto height = (biome - 0.4) * 0.9;
        height = std::max(-0.3, height);
        writeTerrain<GenerateBiomes>(heightData, biomoData, i, radiusD,
                                     height, biome, 0.0);
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval12(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    const auto scale = param0;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto latitude = std::abs(std::asin(static_cast<double>(vertex.y))) *
                              2.0 / 3.14159265358979323846;
        const auto px = static_cast<double>(vertex.x);
        const auto py = static_cast<double>(vertex.y) * 2.5 * modY;
        const auto pz = static_cast<double>(vertex.z);
        const auto sx = px * scale;
        const auto sy = py * scale;
        const auto sz = pz * scale;
        const auto warp = noise1.Noise3DFBM(sx, sy, sz, 3, 0.4) * 0.2;
        const auto [ridge, fbmInit] = noise0.RidgedAndFBM3D(
            sx, sy - warp, sz, 6, 0.7, 0.8, 0.6, 0.7, 2.0);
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
    }
}

template <bool GenerateBiomes>
void TerrainEvaluator::eval13(PlanetRawData &data, const int *indices,
                              std::size_t count) const {
    const auto scale = param0;
    auto *heightData = data.heightData().data();
    auto *biomoData = data.biomoData().data();
    const auto *vertices = data.vertices().data();
    for (std::size_t idx = 0; idx < count; ++idx) {
        const int i = indices == nullptr ? static_cast<int>(idx) : indices[idx];
        const auto &vertex = vertices[static_cast<std::size_t>(i)];
        const auto px = static_cast<double>(vertex.x) * radiusD;
        const auto py = static_cast<double>(vertex.y) * radiusD;
        const auto pz = static_cast<double>(vertex.z) * radiusD;
        auto value = remap(-1.0, 1.0, 0.0, 1.0,
                           noise0.Noise3DFBM(px * scale, py * scale,
                                             pz * scale, 6));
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
    for (std::size_t idx = 0; idx < count; ++idx) {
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
        double biome = 0.0;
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
