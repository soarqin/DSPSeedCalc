#include "planet_raw_data.hh"

#include "planet_algorithm.hh"
#include "../util/instrumentation.hh"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>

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

float PlanetRawData::queryHeight(Vector3 value) {
    DSP_INSTRUMENT(++util::instrumentation::local().terrainHeightQueries);
    value.normalize();
    const int hash = positionHash(value);
    const int start = indexMapPtr[static_cast<std::size_t>(hash)];
    const float radius = queryHeightRadius;
    const float radiusSquared = queryHeightRadiusSquared;
    const int rowStride = strideValue;
    const int len = dataLengthValue;
    const Vector3 *verts = vertexPtr;
    const auto *gen = heightGeneration.data();
    const auto stamp = currentHeightGeneration;
    const bool lazy = lazyTerrainActive;
    int missing[25];
    int weightedIndices[25];
    float weightedDistances[25];
    std::size_t missingCount = 0;
    std::size_t weightedCount = 0;
    const bool interior =
        start - 1 - rowStride >= 0 && start + 3 + 3 * rowStride < len;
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
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp)
                    missing[missingCount++] = index;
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
                if (lazy && gen[static_cast<std::size_t>(index)] != stamp)
                    missing[missingCount++] = index;
            }
        }
    }
    if (lazy && weightedCount == 0 && gen[0] != stamp)
        missing[missingCount++] = 0;
    if (missingCount > 0)
        ensureLazyHeights(missing, missingCount);

    const auto *heights = heightValues.data();
    float weightSum = 0.0f;
    float heightSum = 0.0f;
    const double radiusD = static_cast<double>(radius);
    for (std::size_t i = 0; i < weightedCount; ++i) {
        const int index = weightedIndices[i];
        const float distance = weightedDistances[i];
        // Each managed statement rounds once: the expression itself is
        // evaluated in double.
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

}
