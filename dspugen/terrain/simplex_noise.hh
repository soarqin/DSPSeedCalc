#pragma once

#include <array>
#include <cstdint>
#include <utility>
#if defined(__AVX2__)
#include <immintrin.h>
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

namespace dspugen::terrain {

// Port of the game's managed SimplexNoise class.  All coordinates and
// intermediate values intentionally remain double precision, matching the
// Mono implementation used by the recorded DSP build.
class SimplexNoise {
public:
    SimplexNoise();
    explicit SimplexNoise(int seed);

    void init(int seed);

    [[nodiscard]] double Noise(double xin) const;
    [[nodiscard]] double Noise(double xin, double yin) const;
    [[nodiscard]] double Noise(double xin, double yin, double zin) const;
    [[nodiscard]] double Noise(double x, double y, double z, double w) const;
    // Evaluates two independent 3D noise samples in parallel (AVX2/SSE2 or
    // WASM SIMD128), producing bit-identical results to two Noise(x, y, z) calls.
    void Noise2x(double x0, double y0, double z0,
                 double x1, double y1, double z1,
                 double &out0, double &out1) const;
    // Evaluates four independent 3D noise samples in parallel (4-wide AVX2 on
    // x86-64, 2x 2-wide SIMD128 on WASM), bit-identical to four Noise() calls.
    void Noise4x(const double x[4], const double y[4], const double z[4],
                 double out[4]) const;

#if defined(__AVX2__)
    [[nodiscard]] __m256d Noise4xVec(__m256d vx, __m256d vy, __m256d vz) const;
    [[nodiscard]] __m256d Noise3DFBM4vVec(__m256d vx, __m256d vy, __m256d vz,
                                          int nOctaves,
                                          double deltaAmp = 0.5,
                                          double deltaWLen = 2.0) const;
    [[nodiscard]] __m256d Noise3DFBMInitialAmp4vVec(__m256d vx, __m256d vy,
                                                    __m256d vz, int nOctaves,
                                                    double deltaAmp = 0.5,
                                                    double deltaWLen = 2.0,
                                                    double initialAmp = 0.5) const;
    void RidgedAndFBM3D4vVec(__m256d vx, __m256d vy, __m256d vz, int nOctaves,
                             double ridgedDeltaAmp, double ridgedInitialAmp,
                             double fbmDeltaAmp, double fbmInitialAmp,
                             double deltaWLen, __m256d &outRidged,
                             __m256d &outFbm) const;
#elif defined(__wasm_simd128__)
    [[nodiscard]] v128_t Noise2xVec(v128_t vx, v128_t vy, v128_t vz) const;
    [[nodiscard]] v128_t Noise3DFBM2vVec(v128_t vx, v128_t vy, v128_t vz,
                                         int nOctaves,
                                         double deltaAmp = 0.5,
                                         double deltaWLen = 2.0) const;
    [[nodiscard]] v128_t Noise3DFBMInitialAmp2vVec(v128_t vx, v128_t vy,
                                                   v128_t vz, int nOctaves,
                                                   double deltaAmp = 0.5,
                                                   double deltaWLen = 2.0,
                                                   double initialAmp = 0.5) const;
    void RidgedAndFBM3D2vVec(v128_t vx, v128_t vy, v128_t vz, int nOctaves,
                             double ridgedDeltaAmp, double ridgedInitialAmp,
                             double fbmDeltaAmp, double fbmInitialAmp,
                             double deltaWLen, v128_t &outRidged,
                             v128_t &outFbm) const;
#endif

    [[nodiscard]] double Noise2DFBM(double x, double y, int nOctaves,
                                    double deltaAmp = 0.5,
                                    double deltaWLen = 2.0) const;
    [[nodiscard]] double Noise3DFBM(double x, double y, double z, int nOctaves,
                                    double deltaAmp = 0.5,
                                    double deltaWLen = 2.0) const;
    [[nodiscard]] double Noise3DFBMInitialAmp(double x, double y, double z,
                                              int nOctaves,
                                              double deltaAmp = 0.5,
                                              double deltaWLen = 2.0,
                                              double initialAmp = 0.5) const;
    [[nodiscard]] double RidgedNoise(double x, double y, double z, int nOctaves,
                                     double deltaAmp = 0.5,
                                     double deltaWLen = 2.0,
                                     double initialAmp = 0.5) const;
    // Evaluates RidgedNoise and Noise3DFBMInitialAmp over identical octave
    // coordinates in a single pass, halving Noise(x, y, z) calls while
    // preserving bit-exact summation order.
    [[nodiscard]] std::pair<double, double> RidgedAndFBM3D(
        double x, double y, double z, int nOctaves,
        double ridgedDeltaAmp, double ridgedInitialAmp,
        double fbmDeltaAmp, double fbmInitialAmp,
        double deltaWLen = 2.0) const;

private:
    struct Grad {
        double x;
        double y;
        double z;
        double w;
    };

    struct Grad3 {
        double x;
        double y;
        double z;
    };

    static int fastFloor(double value);
    static double dot(const Grad3 &gradient, double x, double y);
    static double dot(const Grad3 &gradient, double x, double y, double z);
    static double dot(const Grad &gradient, double x, double y, double z,
                      double w);

    void initMember();
    void initMember(int seed);

    static const std::array<Grad3, 12> grad3;
    static const std::array<Grad, 32> grad4;
    static const std::array<std::uint8_t, 256> p;

    std::array<std::uint8_t, 512> perm{};
    std::array<std::uint8_t, 512> permMod12{};
};

}
