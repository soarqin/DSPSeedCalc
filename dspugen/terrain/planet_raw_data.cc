#include "planet_raw_data.hh"

#include "planet_algorithm.hh"
#include "../util/instrumentation.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#if defined(__AVX2__)
#include <immintrin.h>
#define DSP_HAS_AVX2 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define DSP_HAS_WASM_SIMD 1
#endif

namespace dspugen::terrain {

namespace {

constexpr std::array<Vector3, 6> poles = {{
    {1.0f, 0.0f, 0.0f},
    {-1.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f},
    {0.0f, -1.0f, 0.0f},
    {0.0f, 0.0f, 1.0f},
    {0.0f, 0.0f, -1.0f},
}};

inline int transCoord(float value, int precision) {
    auto result = static_cast<int>((std::sqrt(value + 0.23f) - 0.4795832f) /
                                   0.6294705f * static_cast<float>(precision));
    if (result >= precision) result = precision - 1;
    return result;
}

inline int computePositionHash(Vector3 value, int corner,
                               int indexMapPrecision,
                               int indexMapFaceStride,
                               int indexMapCornerStride) {
    if (corner == 0)
        corner = (value.x > 0.0f ? 1 : 0) + (value.y > 0.0f ? 2 : 0) +
                 (value.z > 0.0f ? 4 : 0);
    if (value.x < 0.0f) value.x = 0.0f - value.x;
    if (value.y < 0.0f) value.y = 0.0f - value.y;
    if (value.z < 0.0f) value.z = 0.0f - value.z;
    if (static_cast<double>(value.x) < 1.0E-06 &&
        static_cast<double>(value.y) < 1.0E-06 &&
        static_cast<double>(value.z) < 1.0E-06)
        return 0;
    int face;
    int u;
    int v;
    if (value.x >= value.y && value.x >= value.z) {
        face = 0;
        u = transCoord(value.z / value.x, indexMapPrecision);
        v = transCoord(value.y / value.x, indexMapPrecision);
    } else if (value.y >= value.x && value.y >= value.z) {
        face = 1;
        u = transCoord(value.x / value.y, indexMapPrecision);
        v = transCoord(value.z / value.y, indexMapPrecision);
    } else {
        face = 2;
        u = transCoord(value.x / value.z, indexMapPrecision);
        v = transCoord(value.y / value.z, indexMapPrecision);
    }
    return u + v * indexMapPrecision + face * indexMapFaceStride +
           corner * indexMapCornerStride;
}

void buildIndexMapForGrid(int precision, const std::vector<Vector3> &vertices,
                          std::vector<int> &indexMap) {
    const int indexMapPrecision = precision >> 2;
    const int indexMapFaceStride = indexMapPrecision * indexMapPrecision;
    const int indexMapCornerStride = indexMapFaceStride * 3;
    const int dataLength = (precision + 1) * (precision + 1) * 4;
    indexMap.assign(static_cast<std::size_t>(indexMapCornerStride * 8), -1);
    const int faceStride = (precision + 1) * 2;
    const int faceSize = precision + 1;
    static constexpr int corners[8] = {7, 5, 6, 4, 2, 0, 3, 1};
    for (int j = 0; j < dataLength; ++j) {
        const int num3 = j % faceStride;
        const int num4 = j / faceStride;
        const int num5 = num3 % faceSize;
        const int num6 = num4 % faceSize;
        const int num7 = (((num3 >= faceSize) ? 1 : 0) +
                          ((num4 >= faceSize) ? 1 : 0) * 2) * 2 +
                         ((num5 < num6) ? 1 : 0);
        const int hash = computePositionHash(
            vertices[static_cast<std::size_t>(j)], corners[num7],
            indexMapPrecision, indexMapFaceStride, indexMapCornerStride);
        if (indexMap[static_cast<std::size_t>(hash)] == -1)
            indexMap[static_cast<std::size_t>(hash)] = j;
    }
    for (std::size_t i = 1; i < indexMap.size(); ++i)
        if (indexMap[i] == -1) indexMap[i] = indexMap[i - 1];
}

std::shared_ptr<PlanetRawData::SharedGrid> buildUncachedGrid(int precision) {
    auto grid = std::make_shared<PlanetRawData::SharedGrid>();
    grid->precision = precision;
    const int dataLength = (precision + 1) * (precision + 1) * 4;
    const int indexMapPrecision = precision >> 2;
    const int indexMapFaceStride = indexMapPrecision * indexMapPrecision;
    const int indexMapCornerStride = indexMapFaceStride * 3;
    grid->vertices.resize(static_cast<std::size_t>(dataLength));
    grid->indexMap.assign(static_cast<std::size_t>(indexMapCornerStride * 8), -1);
    const int faceStride = (precision + 1) * 2;
    const int faceSize = precision + 1;
    for (int j = 0; j < dataLength; ++j) {
        const int num3 = j % faceStride;
        const int num4 = j / faceStride;
        const int num5 = num3 % faceSize;
        const int num6 = num4 % faceSize;
        const int num7 = (((num3 >= faceSize) ? 1 : 0) +
                          ((num4 >= faceSize) ? 1 : 0) * 2) * 2 +
                         ((num5 < num6) ? 1 : 0);
        float num8 = static_cast<float>((num5 >= num6) ? precision - num5 : num5);
        float num9 = static_cast<float>((num5 >= num6) ? num6 : precision - num6);
        const float num10 = static_cast<float>(precision) - num9;
        num9 /= static_cast<float>(precision);
        num8 = (num10 > 0.0f) ? num8 / num10 : 0.0f;
        Vector3 a;
        Vector3 a2;
        Vector3 b;
        int corner;
        switch (num7) {
        case 0: a = poles[2]; a2 = poles[0]; b = poles[4]; corner = 7; break;
        case 1: a = poles[3]; a2 = poles[4]; b = poles[0]; corner = 5; break;
        case 2: a = poles[2]; a2 = poles[4]; b = poles[1]; corner = 6; break;
        case 3: a = poles[3]; a2 = poles[1]; b = poles[4]; corner = 4; break;
        case 4: a = poles[2]; a2 = poles[1]; b = poles[5]; corner = 2; break;
        case 5: a = poles[3]; a2 = poles[5]; b = poles[1]; corner = 0; break;
        case 6: a = poles[2]; a2 = poles[5]; b = poles[0]; corner = 3; break;
        case 7: a = poles[3]; a2 = poles[0]; b = poles[5]; corner = 1; break;
        default: a = poles[2]; a2 = poles[0]; b = poles[4]; corner = 7; break;
        }
        const auto vertex = slerp(slerp(a, b, num9), slerp(a2, b, num9), num8);
        grid->vertices[static_cast<std::size_t>(j)] = vertex;
        const int hash = computePositionHash(
            vertex, corner, indexMapPrecision, indexMapFaceStride,
            indexMapCornerStride);
        if (grid->indexMap[static_cast<std::size_t>(hash)] == -1)
            grid->indexMap[static_cast<std::size_t>(hash)] = j;
    }
    for (std::size_t i = 1; i < grid->indexMap.size(); ++i)
        if (grid->indexMap[i] == -1) grid->indexMap[i] = grid->indexMap[i - 1];
    return grid;
}

struct GridRegistry {
    std::mutex mutex;
    std::map<int, std::vector<Vector3>> installedGrids;
    std::map<int, std::shared_ptr<const PlanetRawData::SharedGrid>> builtGrids;
};

GridRegistry &gridRegistry() {
    static GridRegistry registry;
    return registry;
}

}

bool PlanetRawData::installVertexGrid(int precision,
                                      const std::vector<Vector3> &vertices) {
    const auto expected =
        static_cast<std::size_t>((precision + 1) * (precision + 1) * 4);
    if (vertices.size() != expected) return false;
    auto grid = std::make_shared<SharedGrid>();
    grid->precision = precision;
    grid->vertices = vertices;
    buildIndexMapForGrid(precision, grid->vertices, grid->indexMap);
    auto &registry = gridRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.installedGrids[precision] = vertices;
    registry.builtGrids[precision] = std::move(grid);
    return true;
}

bool PlanetRawData::hasVertexGrid(int precision) {
    auto &registry = gridRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    return registry.installedGrids.count(precision) != 0;
}

PlanetRawData::PlanetRawData(int precision)
    : precisionValue(precision),
      dataLengthValue((precision + 1) * (precision + 1) * 4),
      strideValue((precision + 1) * 2),
      indexMapPrecision(precision >> 2),
      indexMapFaceStride(indexMapPrecision * indexMapPrecision),
      indexMapCornerStride(indexMapFaceStride * 3),
      queryIndexRadiusSquared(
          (MathfPi / static_cast<float>(precision * 2) * 0.25f) *
          (MathfPi / static_cast<float>(precision * 2) * 0.25f)),
      queryHeightRadius(MathfPi / static_cast<float>(precision * 2) * 1.2f),
      queryHeightRadiusSquared(queryHeightRadius * queryHeightRadius),
      heightValues(static_cast<std::size_t>(dataLengthValue)),
      biomoValues(static_cast<std::size_t>(dataLengthValue)),
      heightGeneration(static_cast<std::size_t>(dataLengthValue)) {}

PlanetRawData::~PlanetRawData() = default;
PlanetRawData::PlanetRawData(PlanetRawData &&) noexcept = default;
PlanetRawData &PlanetRawData::operator=(PlanetRawData &&) noexcept = default;

void PlanetRawData::clearTerrain() {
    std::fill(heightValues.begin(), heightValues.end(), 0);
    std::fill(biomoValues.begin(), biomoValues.end(), 0);
}

void PlanetRawData::calcVerts() {
    std::shared_ptr<const SharedGrid> grid;
    {
        auto &registry = gridRegistry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        const auto found = registry.builtGrids.find(precisionValue);
        if (found != registry.builtGrids.end()) {
            grid = found->second;
        }
    }
    if (!grid) {
        auto built = buildUncachedGrid(precisionValue);
        auto &registry = gridRegistry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        auto [it, inserted] =
            registry.builtGrids.emplace(precisionValue, std::move(built));
        grid = it->second;
    }
    ownedVertexData.clear();
    sharedGrid = std::move(grid);
    vertexPtr = sharedGrid->vertices.data();
    indexMapPtr = sharedGrid->indexMap.data();
}

const std::vector<Vector3> &PlanetRawData::vertices() const {
    if (!ownedVertexData.empty()) return ownedVertexData;
    if (sharedGrid) return sharedGrid->vertices;
    static const std::vector<Vector3> empty;
    return empty;
}

std::vector<Vector3> &PlanetRawData::vertices() {
    if (ownedVertexData.empty()) {
        if (sharedGrid)
            ownedVertexData = sharedGrid->vertices;
        else
            ownedVertexData.resize(static_cast<std::size_t>(dataLengthValue));
        vertexPtr = ownedVertexData.data();
    }
    return ownedVertexData;
}

int PlanetRawData::trans(float value, int precision) const {
    return transCoord(value, precision);
}

int PlanetRawData::positionHash(Vector3 value, int corner) const {
    return computePositionHash(value, corner, indexMapPrecision,
                               indexMapFaceStride, indexMapCornerStride);
}

int PlanetRawData::queryIndex(Vector3 value) const {
    value.normalize();
    const int hash = positionHash(value);
    const int start = indexMapPtr[static_cast<std::size_t>(hash)];
    const float radiusSquared = queryIndexRadiusSquared;
    int result = start;
    float best = 10.0f;
    const int rowStride = strideValue;
    const int len = dataLengthValue;
    const Vector3 *verts = vertexPtr;
    for (int i = -1; i <= 3; ++i) {
        for (int j = -1; j <= 3; ++j) {
            const int index = start + i + j * rowStride;
            if (index < 0 || index >= len) continue;
            const float distance =
                (verts[static_cast<std::size_t>(index)] - value).sqrMagnitude();
            if (distance < radiusSquared) return index;
            if (distance < best) {
                best = distance;
                result = index;
            }
        }
    }
    return result;
}

void PlanetRawData::beginLazyTerrain(int algorithmId, int seed, float radius,
                                     double modX, double modY) {
    if (++currentHeightGeneration == 0) {
        std::fill(heightGeneration.begin(), heightGeneration.end(), 0);
        currentHeightGeneration = 1;
    }
    if (!lazyEvaluator)
        lazyEvaluator = std::make_unique<TerrainEvaluator>();
    (void)lazyEvaluator->init(algorithmId, seed, radius, modX, modY, false);
    lazyTerrainActive = true;
}

void PlanetRawData::endLazyTerrain() {
    lazyTerrainActive = false;
}

void PlanetRawData::ensureLazyHeights(const int *indices, std::size_t count) {
    if (!lazyTerrainActive || count == 0) return;
    DSP_INSTRUMENT(
        ++util::instrumentation::local().terrainSparseBatches;
        util::instrumentation::local().terrainVertexEvaluations += count;
    );
    lazyEvaluator->evaluateHeights(*this, indices, count);
    auto *gen = heightGeneration.data();
    const auto stamp = currentHeightGeneration;
    for (std::size_t i = 0; i < count; ++i)
        gen[static_cast<std::size_t>(indices[i])] = stamp;
}

std::size_t PlanetRawData::collectHeightWindow(Vector3 value,
                                               int *weightedIndices,
                                               float *weightedDistances,
                                               int *missing,
                                               std::size_t &missingCount) {
    DSP_INSTRUMENT(++util::instrumentation::local().terrainHeightQueries);
    value.normalize();
    const int hash = positionHash(value);
    const int start = indexMapPtr[static_cast<std::size_t>(hash)];
    const float radiusSquared = queryHeightRadiusSquared;
    const int rowStride = strideValue;
    const int len = dataLengthValue;
    const Vector3 *verts = vertexPtr;
    auto *gen = heightGeneration.data();
    const auto stamp = currentHeightGeneration;
    const bool lazy = lazyTerrainActive;
    std::size_t weightedCount = 0;
    const bool interior =
        start - 1 - rowStride >= 0 && start + 3 + 3 * rowStride < len;
#if defined(DSP_HAS_AVX2)
    if (interior) {
        const __m128 vValX = _mm_set1_ps(value.x);
        const __m128 vValY = _mm_set1_ps(value.y);
        const __m128 vValZ = _mm_set1_ps(value.z);
        const __m128 vRadSq = _mm_set1_ps(radiusSquared);
        alignas(16) float rowDist[5][8];
        unsigned rowMask[5];
        unsigned colMask = 0;
        int rowBase = start - 1 - rowStride;
        for (int jr = 0; jr < 5; ++jr, rowBase += rowStride) {
            // Load 4 contiguous AoS Vector3s (48 bytes = 1 cache line) and
            // transpose 4x3 in registers so each row touches only 1 L3 line.
            const float *p = &verts[static_cast<std::size_t>(rowBase)].x;
            const __m128 v0 = _mm_loadu_ps(p);      // [x0, y0, z0, x1]
            const __m128 v1 = _mm_loadu_ps(p + 4);  // [y1, z1, x2, y2]
            const __m128 v2 = _mm_loadu_ps(p + 8);  // [z2, x3, y3, z3]
            const __m128 tx = _mm_shuffle_ps(v1, v2, _MM_SHUFFLE(1, 1, 2, 2));
            const __m128 fx = _mm_sub_ps(_mm_shuffle_ps(v0, tx, _MM_SHUFFLE(2, 0, 3, 0)), vValX);
            const __m128 ty0 = _mm_shuffle_ps(v0, v1, _MM_SHUFFLE(0, 0, 1, 1));
            const __m128 ty1 = _mm_shuffle_ps(v1, v2, _MM_SHUFFLE(2, 2, 3, 3));
            const __m128 fy = _mm_sub_ps(_mm_shuffle_ps(ty0, ty1, _MM_SHUFFLE(2, 0, 2, 0)), vValY);
            const __m128 tz = _mm_shuffle_ps(v0, v1, _MM_SHUFFLE(1, 1, 2, 2));
            const __m128 fz = _mm_sub_ps(_mm_shuffle_ps(tz, v2, _MM_SHUFFLE(3, 0, 2, 0)), vValZ);
            const __m256d dx = _mm256_cvtps_pd(fx);
            const __m256d dy = _mm256_cvtps_pd(fy);
            const __m256d dz = _mm256_cvtps_pd(fz);
            const __m256d d2 = _mm256_add_pd(
                _mm256_add_pd(_mm256_mul_pd(dx, dx), _mm256_mul_pd(dy, dy)),
                _mm256_mul_pd(dz, dz));
            const __m128 dist4 = _mm256_cvtpd_ps(d2);
            unsigned m = static_cast<unsigned>(_mm_movemask_ps(
                _mm_cmple_ps(dist4, vRadSq)));
            if (m != 0) _mm_store_ps(rowDist[jr], dist4);
            const float d4 =
                (verts[static_cast<std::size_t>(rowBase + 4)] - value)
                    .sqrMagnitude();
            if (!(d4 > radiusSquared)) {
                rowDist[jr][4] = d4;
                m |= 16u;
            }
            rowMask[jr] = m;
            colMask |= m;
        }
        // Emit hits in exact (i = -1..3 outer, j = -1..3 inner) order so
        // weightSum / heightSum accumulation stays bit-identical.
        for (int ic = 0; ic < 5; ++ic) {
            if (!((colMask >> ic) & 1u)) continue;
            int index = start + (ic - 1) - rowStride;
            for (int jr = 0; jr < 5; ++jr, index += rowStride) {
                if (!((rowMask[jr] >> ic) & 1u)) continue;
                weightedIndices[weightedCount] = index;
                weightedDistances[weightedCount] = rowDist[jr][ic];
                ++weightedCount;
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp) {
                    gen[static_cast<std::size_t>(index)] = stamp;
                    missing[missingCount++] = index;
                }
            }
        }
    } else
#elif defined(DSP_HAS_WASM_SIMD)
    if (interior) {
        const v128_t vValX = wasm_f32x4_splat(value.x);
        const v128_t vValY = wasm_f32x4_splat(value.y);
        const v128_t vValZ = wasm_f32x4_splat(value.z);
        const v128_t vRadSq = wasm_f32x4_splat(radiusSquared);
        float rowDist[5][5];
        unsigned rowMask[5];
        unsigned colMask = 0;
        int rowBase = start - 1 - rowStride;
        for (int jr = 0; jr < 5; ++jr, rowBase += rowStride) {
            const float *p = &verts[static_cast<std::size_t>(rowBase)].x;
            const v128_t v0 = wasm_v128_load(p);
            const v128_t v1 = wasm_v128_load(p + 4);
            const v128_t v2 = wasm_v128_load(p + 8);
            const v128_t tx = wasm_i32x4_shuffle(v1, v2, 2, 2, 5, 5);
            const v128_t fx = wasm_f32x4_sub(wasm_i32x4_shuffle(v0, tx, 0, 3, 4, 6), vValX);
            const v128_t ty0 = wasm_i32x4_shuffle(v0, v1, 1, 1, 4, 4);
            const v128_t ty1 = wasm_i32x4_shuffle(v1, v2, 3, 3, 6, 6);
            const v128_t fy = wasm_f32x4_sub(wasm_i32x4_shuffle(ty0, ty1, 0, 2, 4, 6), vValY);
            const v128_t tz = wasm_i32x4_shuffle(v0, v1, 2, 2, 5, 5);
            const v128_t fz = wasm_f32x4_sub(wasm_i32x4_shuffle(tz, v2, 0, 2, 4, 7), vValZ);
            const v128_t dx0 = wasm_f64x2_promote_low_f32x4(fx);
            const v128_t dy0 = wasm_f64x2_promote_low_f32x4(fy);
            const v128_t dz0 = wasm_f64x2_promote_low_f32x4(fz);
            const v128_t d2_0 = wasm_f64x2_add(
                wasm_f64x2_add(wasm_f64x2_mul(dx0, dx0), wasm_f64x2_mul(dy0, dy0)),
                wasm_f64x2_mul(dz0, dz0));
            const v128_t dx1 = wasm_f64x2_promote_low_f32x4(
                wasm_i32x4_shuffle(fx, fx, 2, 3, 2, 3));
            const v128_t dy1 = wasm_f64x2_promote_low_f32x4(
                wasm_i32x4_shuffle(fy, fy, 2, 3, 2, 3));
            const v128_t dz1 = wasm_f64x2_promote_low_f32x4(
                wasm_i32x4_shuffle(fz, fz, 2, 3, 2, 3));
            const v128_t d2_1 = wasm_f64x2_add(
                wasm_f64x2_add(wasm_f64x2_mul(dx1, dx1), wasm_f64x2_mul(dy1, dy1)),
                wasm_f64x2_mul(dz1, dz1));
            const v128_t dist4 = wasm_i32x4_shuffle(
                wasm_f32x4_demote_f64x2_zero(d2_0),
                wasm_f32x4_demote_f64x2_zero(d2_1), 0, 1, 4, 5);
            unsigned m = static_cast<unsigned>(
                wasm_i32x4_bitmask(wasm_f32x4_le(dist4, vRadSq)));
            if (m != 0) wasm_v128_store(rowDist[jr], dist4);
            const float d4 =
                (verts[static_cast<std::size_t>(rowBase + 4)] - value)
                    .sqrMagnitude();
            if (!(d4 > radiusSquared)) {
                rowDist[jr][4] = d4;
                m |= 16u;
            }
            rowMask[jr] = m;
            colMask |= m;
        }
        for (int ic = 0; ic < 5; ++ic) {
            if (!((colMask >> ic) & 1u)) continue;
            int index = start + (ic - 1) - rowStride;
            for (int jr = 0; jr < 5; ++jr, index += rowStride) {
                if (!((rowMask[jr] >> ic) & 1u)) continue;
                weightedIndices[weightedCount] = index;
                weightedDistances[weightedCount] = rowDist[jr][ic];
                ++weightedCount;
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp) {
                    gen[static_cast<std::size_t>(index)] = stamp;
                    missing[missingCount++] = index;
                }
            }
        }
    } else
#endif
    if (interior) {
        for (int i = -1; i <= 3; ++i) {
            int index = start + i - rowStride;
            for (int j = -1; j <= 3; ++j, index += rowStride) {
                const float distance =
                    (verts[static_cast<std::size_t>(index)] - value)
                        .sqrMagnitude();
                if (distance > radiusSquared) continue;
                weightedIndices[weightedCount] = index;
                weightedDistances[weightedCount] = distance;
                ++weightedCount;
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp) {
                    gen[static_cast<std::size_t>(index)] = stamp;
                    missing[missingCount++] = index;
                }
            }
        }
    } else {
        for (int i = -1; i <= 3; ++i) {
            int index = start + i - rowStride;
            for (int j = -1; j <= 3; ++j, index += rowStride) {
                if (index < 0 || index >= len) continue;
                const float distance =
                    (verts[static_cast<std::size_t>(index)] - value)
                        .sqrMagnitude();
                if (distance > radiusSquared) continue;
                weightedIndices[weightedCount] = index;
                weightedDistances[weightedCount] = distance;
                ++weightedCount;
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp) {
                    gen[static_cast<std::size_t>(index)] = stamp;
                    missing[missingCount++] = index;
                }
            }
        }
    }
    if (lazy && weightedCount == 0 && gen[0] != stamp) {
        gen[0] = stamp;
        missing[missingCount++] = 0;
    }
    return weightedCount;
}

float PlanetRawData::computeWeightedHeight(const int *weightedIndices,
                                           const float *weightedDistances,
                                           std::size_t weightedCount) const {
    const auto *heights = heightValues.data();
    float weightSum = 0.0f;
    float heightSum = 0.0f;
    const double radiusD = static_cast<double>(queryHeightRadius);
    std::size_t wi = 0;
#if defined(DSP_HAS_AVX2)
    if (weightedCount >= 4) {
        const __m256d vOne = _mm256_set1_pd(1.0);
        const __m256d vRadD = _mm256_set1_pd(radiusD);
        for (; wi + 3 < weightedCount; wi += 4) {
            const __m256d d4 = _mm256_cvtps_pd(_mm_loadu_ps(weightedDistances + wi));
            const __m256d sq = _mm256_cvtps_pd(_mm256_cvtpd_ps(_mm256_sqrt_pd(d4)));
            const __m128 w4 = _mm256_cvtpd_ps(
                _mm256_sub_pd(vOne, _mm256_div_pd(sq, vRadD)));
            alignas(16) float weights[4];
            _mm_store_ps(weights, w4);
            for (std::size_t k = 0; k < 4; ++k) {
                const float weight = weights[k];
                const float height = static_cast<float>(static_cast<int>(
                    heights[static_cast<std::size_t>(weightedIndices[wi + k])]));
                weightSum = static_cast<float>(static_cast<double>(weightSum) +
                                               static_cast<double>(weight));
                heightSum = static_cast<float>(static_cast<double>(heightSum) +
                                               static_cast<double>(height) *
                                                   static_cast<double>(weight));
            }
        }
    }
#elif defined(DSP_HAS_WASM_SIMD)
    if (weightedCount >= 2) {
        const v128_t vOne = wasm_f64x2_splat(1.0);
        const v128_t vRadD = wasm_f64x2_splat(radiusD);
        for (; wi + 1 < weightedCount; wi += 2) {
            const v128_t d2 = wasm_f64x2_make(
                static_cast<double>(weightedDistances[wi]),
                static_cast<double>(weightedDistances[wi + 1]));
            const v128_t sq = wasm_f64x2_promote_low_f32x4(
                wasm_f32x4_demote_f64x2_zero(wasm_f64x2_sqrt(d2)));
            const v128_t w2 = wasm_f32x4_demote_f64x2_zero(
                wasm_f64x2_sub(vOne, wasm_f64x2_div(sq, vRadD)));
            const float w0 = wasm_f32x4_extract_lane(w2, 0);
            const float w1 = wasm_f32x4_extract_lane(w2, 1);
            const float h0 = static_cast<float>(static_cast<int>(
                heights[static_cast<std::size_t>(weightedIndices[wi])]));
            weightSum = static_cast<float>(static_cast<double>(weightSum) +
                                           static_cast<double>(w0));
            heightSum = static_cast<float>(static_cast<double>(heightSum) +
                                           static_cast<double>(h0) *
                                               static_cast<double>(w0));
            const float h1 = static_cast<float>(static_cast<int>(
                heights[static_cast<std::size_t>(weightedIndices[wi + 1])]));
            weightSum = static_cast<float>(static_cast<double>(weightSum) +
                                           static_cast<double>(w1));
            heightSum = static_cast<float>(static_cast<double>(heightSum) +
                                           static_cast<double>(h1) *
                                               static_cast<double>(w1));
        }
    }
#endif
    for (; wi < weightedCount; ++wi) {
        const int index = weightedIndices[wi];
        const float distance = weightedDistances[wi];
        const float weight = static_cast<float>(
            1.0 - static_cast<double>(static_cast<float>(std::sqrt(
                      static_cast<double>(distance)))) /
                      radiusD);
        const float height = static_cast<float>(
            static_cast<int>(heights[static_cast<std::size_t>(index)]));
        weightSum = static_cast<float>(static_cast<double>(weightSum) +
                                       static_cast<double>(weight));
        heightSum = static_cast<float>(static_cast<double>(heightSum) +
                                       static_cast<double>(height) *
                                           static_cast<double>(weight));
    }
    if (weightSum == 0.0f)
        return static_cast<float>(static_cast<double>(static_cast<int>(heights[0])) *
                                  static_cast<double>(0.01f));
    return static_cast<float>(static_cast<double>(heightSum) /
                              static_cast<double>(weightSum) *
                              static_cast<double>(0.01f));
}

float PlanetRawData::queryHeight(Vector3 value) {
    int missing[25];
    int weightedIndices[25];
    float weightedDistances[25];
    std::size_t missingCount = 0;
    const std::size_t weightedCount = collectHeightWindow(
        value, weightedIndices, weightedDistances, missing, missingCount);
    if (missingCount > 0)
        ensureLazyHeights(missing, missingCount);
    return computeWeightedHeight(weightedIndices, weightedDistances, weightedCount);
}

void PlanetRawData::queryHeightsBatch(const Vector3 *positions,
                                      float *outHeights,
                                      std::size_t count) {
    if (!lazyTerrainActive || count <= 1) {
        for (std::size_t i = 0; i < count; ++i)
            outHeights[i] = queryHeight(positions[i]);
        return;
    }
    constexpr std::size_t kChunk = 32;
    int batchIndices[kChunk][25];
    float batchDists[kChunk][25];
    std::uint8_t batchCounts[kChunk];
    int missing[kChunk * 25];
    for (std::size_t base = 0; base < count; base += kChunk) {
        const std::size_t n = std::min(kChunk, count - base);
        std::size_t missingCount = 0;
        for (std::size_t p = 0; p < n; ++p) {
            batchCounts[p] = static_cast<std::uint8_t>(collectHeightWindow(
                positions[base + p], batchIndices[p], batchDists[p],
                missing, missingCount));
        }
        if (missingCount > 0)
            ensureLazyHeights(missing, missingCount);
        for (std::size_t p = 0; p < n; ++p) {
            outHeights[base + p] = computeWeightedHeight(
                batchIndices[p], batchDists[p], batchCounts[p]);
        }
    }
}

}
