#pragma once

#include "unity_math.hh"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dspugen::terrain {

class TerrainEvaluator;

class PlanetRawData {
public:
    struct SharedGrid {
        int precision = 0;
        std::vector<Vector3> vertices;
        std::vector<int> indexMap;
    };

    explicit PlanetRawData(int precision);
    ~PlanetRawData();
    PlanetRawData(PlanetRawData &&) noexcept;
    PlanetRawData &operator=(PlanetRawData &&) noexcept;
    PlanetRawData(const PlanetRawData &) = delete;
    PlanetRawData &operator=(const PlanetRawData &) = delete;

    [[nodiscard]] int precision() const { return precisionValue; }
    // Unity exposes this as a precision-derived property, not the current
    // backing-array length. Keep it stable even while a caller fills a buffer.
    [[nodiscard]] int dataLength() const { return dataLengthValue; }
    [[nodiscard]] int stride() const { return strideValue; }
    [[nodiscard]] int substride() const { return precisionValue + 1; }

    // Supplies a vertex grid captured from the running game for one precision.
    // It is retained as an optional oracle fixture for parity checks; the
    // built-in calcVerts() path also reproduces the native Vector3.Slerp grid.
    // When a captured grid is installed it is used verbatim and only the index
    // map is recomputed from it. Returns false if the data length does not
    // match the precision. Global and immutable once set: install it before
    // starting worker threads.
    static bool installVertexGrid(int precision, const std::vector<Vector3> &vertices);
    [[nodiscard]] static bool hasVertexGrid(int precision);

    // Attaches the shared read-only vertex grid and index map for this
    // precision, building them once per process on first request.
    void calcVerts();
    // Clears the per-planet buffers, leaving the precision-derived vertex grid
    // and index map in place so one instance can be reused across planets.
    void clearTerrain();

    [[nodiscard]] const std::vector<Vector3> &vertices() const;
    [[nodiscard]] std::vector<Vector3> &vertices();
    [[nodiscard]] const std::vector<std::uint16_t> &heightData() const { return heightValues; }
    [[nodiscard]] std::vector<std::uint16_t> &heightData() { return heightValues; }
    [[nodiscard]] const std::vector<std::uint8_t> &biomoData() const { return biomoValues; }
    [[nodiscard]] std::vector<std::uint8_t> &biomoData() { return biomoValues; }

    [[nodiscard]] int positionHash(Vector3 value, int corner = 0) const;
    [[nodiscard]] int queryIndex(Vector3 value) const;
    // Starts a per-planet lazy terrain pass. queryHeight evaluates and caches
    // only the grid vertices its interpolation window actually touches.
    void beginLazyTerrain(int algorithmId, int seed, float radius,
                          double modX, double modY);
    void endLazyTerrain();
    [[nodiscard]] float queryHeight(Vector3 value);
    // Evaluates queryHeight for a batch of positions, coalescing all unique
    // missing lazy-terrain vertices into one SIMD-friendly evaluation pass.
    void queryHeightsBatch(const Vector3 *positions, float *outHeights,
                           std::size_t count);
    // Deliberately empty. The reference clears vegetable cells under a vein
    // node, which affects neither queryHeight nor the water rejection test, so
    // there is nothing for the amount summary to track. The call is kept at its
    // original position so the reference sequence stays readable.
    void eraseVegetableAtPoint(Vector3) {}

private:
    void ensureLazyHeights(const int *indices, std::size_t count);
    std::size_t collectHeightWindow(Vector3 value, int *weightedIndices,
                                    float *weightedDistances, int *missing,
                                    std::size_t &missingCount);
    [[nodiscard]] float computeWeightedHeight(const int *weightedIndices,
                                              const float *weightedDistances,
                                              std::size_t weightedCount) const;
    [[nodiscard]] int trans(float value, int precision) const;

    int precisionValue;
    int dataLengthValue;
    int strideValue;
    int indexMapPrecision;
    int indexMapFaceStride;
    int indexMapCornerStride;
    float queryIndexRadiusSquared;
    float queryHeightRadius;
    float queryHeightRadiusSquared;
    std::vector<std::uint16_t> heightValues;
    std::vector<std::uint8_t> biomoValues;
    std::shared_ptr<const SharedGrid> sharedGrid;
    std::vector<Vector3> ownedVertexData;
    const Vector3 *vertexPtr = nullptr;
    const int *indexMapPtr = nullptr;
    std::vector<std::uint32_t> heightGeneration;
    std::uint32_t currentHeightGeneration = 0;
    std::unique_ptr<TerrainEvaluator> lazyEvaluator;
    bool lazyTerrainActive = false;
};

}
