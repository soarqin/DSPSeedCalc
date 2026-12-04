#pragma once

#include "planet_raw_data.hh"
#include "simplex_noise.hh"

#include <array>
#include <cstddef>
#include <cstdint>

namespace dspugen::terrain {

// The first terrain pass only covers algorithms whose managed implementation
// has been ported.  Unsupported IDs must be reported to the caller rather than
// leaving an apparently valid, zero-filled terrain buffer behind.
enum class TerrainGenerationResult {
    Generated,
    UnsupportedAlgorithm,
};

struct PlanetAlgorithmContext {
    PlanetRawData &data;
    int seed;
    float radius;
    // Exact vein summaries only read heightData.  The full terrain oracle keeps
    // this enabled so heightData and biomoData can still be compared byte for
    // byte with the game.
    bool generateBiomes = true;
    // Null generates the complete precision-derived grid.  A non-null list is
    // used by the lazy vein path to evaluate only vertices queryHeight needs.
    const int *indices = nullptr;
    std::size_t indexCount = 0;
};

// Holds per-planet pre-loop terrain state (SimplexNoise permutation tables,
// derived scaling constants, and crater/ellipse tables) so lazy height queries
// initialize once per planet instead of once per queryHeight() batch.
class TerrainEvaluator {
public:
    TerrainGenerationResult init(int algorithmId, int seed, float radius,
                                 double modX, double modY,
                                 bool needBiomes = false);

    void evaluate(PlanetRawData &data, bool generateBiomes,
                  const int *indices = nullptr,
                  std::size_t indexCount = 0) const;

    void evaluateHeights(PlanetRawData &data, const int *indices,
                         std::size_t indexCount) const;

private:
    template <bool GenerateBiomes>
    void dispatch(PlanetRawData &data, const int *indices,
                  std::size_t indexCount) const;

    template <bool GenerateBiomes>
    void eval0(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval1(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval2(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval3(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval4(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval5(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval6(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval7(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval8(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval9(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval10(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval11(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval12(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval13(PlanetRawData &data, const int *indices, std::size_t count) const;
    template <bool GenerateBiomes>
    void eval14(PlanetRawData &data, const int *indices, std::size_t count) const;

    int algoId = -1;
    float radius = 0.0f;
    double radiusD = 0.0;
    double modX = 0.0;
    double modY = 0.0;
    double param0 = 0.0;
    double param1 = 0.0;
    double param2 = 0.0;
    double param3 = 0.0;
    std::uint16_t constHeight = 0;

    SimplexNoise noise0;
    SimplexNoise noise1;
    SimplexNoise noise2;
    SimplexNoise noise3;

    // Algorithm 4 craters (pre-widened to double, SoA layout).
    alignas(32) std::array<double, 80> circleX{};
    alignas(32) std::array<double, 80> circleY{};
    alignas(32) std::array<double, 80> circleZ{};
    alignas(32) std::array<double, 80> circleW{};
    alignas(32) std::array<double, 80> circleHeight{};

    // Algorithm 10 ellipses (pre-widened to double).
    std::array<double, 10> ellipseX{};
    std::array<double, 10> ellipseY{};
    std::array<double, 10> ellipseZ{};
    std::array<double, 10> ellipseR2{};
    std::array<double, 10> ellipseEcc{};
    std::array<double, 10> ellipseHeight{};
};

TerrainGenerationResult dispatchTerrain(int algorithmId,
                                        PlanetAlgorithmContext &context,
                                        double modX,
                                        double modY);

}
