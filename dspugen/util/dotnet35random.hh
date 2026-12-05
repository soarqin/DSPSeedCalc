/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#pragma once
#include "instrumentation.hh"

#include <limits>
#include <cstdint>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

namespace dspugen::util {

class DotNet35Random {
private:
    enum : int {
        MBIG = std::numeric_limits<int>::max(),
        MSEED = 161803398,
        MZ = 0
    };

    // Slots 0..54 hold the 55-element ring (original 1..55 shifted by -1) so
    // all 7 AVX2 256-bit / 14 WASM 128-bit blocks are naturally aligned; slot
    // 55 is a dummy padding slot for full-width vector stores.
    alignas(32) int seedArray[56];
    int pos = 0;

    void refill55();

    inline int nextRaw() {
        if (pos >= 55) refill55();
        const int num = seedArray[pos++];
        DSP_INSTRUMENT(
            auto &counters = instrumentation::local();
            ++counters.rngCalls;
            counters.rngTraceHash ^= static_cast<std::uint32_t>(num);
            counters.rngTraceHash *= 1099511628211ULL;
        );
        return num;
    }

    inline double sample() {
        return static_cast<double>(nextRaw()) * 4.6566128752457969E-10;
    }

public:
    explicit DotNet35Random(int seed);
    inline int next() {
        return static_cast<int>(sample() * 2147483647.0);
    }

    inline int next(int maxValue) {
        if (maxValue < 0) return 0;
        return static_cast<int>(sample() * (double)maxValue);
    }

    inline int next(int minValue, int maxValue) {
        if (minValue > maxValue) return minValue;
        auto num = maxValue - minValue;
        if (num <= 1) return minValue;
        return static_cast<int>((uint64_t)(uint32_t)(sample() * double(num)) + (uint64_t)(int64_t)minValue);
    }
    template<typename T>
    inline void nextBytes(std::vector<uint8_t> &buffer) {
        for (auto &c: buffer) {
            c = static_cast<uint8_t>(sample() * 256.0);
        }
    }
    inline double nextDouble() {
        return sample();
    }

    // Fetches 4 consecutive nextDouble() values in one SIMD conversion when
    // they lie inside the current 55-sample block (94.5% of calls).
    inline void nextDouble4(double out[4]) {
#if !defined(DSP_ENABLE_INSTRUMENTATION)
        if (pos <= 51) {
#if defined(__AVX2__)
            const __m128i raw = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(seedArray + pos));
            pos += 4;
            const __m256d d = _mm256_mul_pd(
                _mm256_cvtepi32_pd(raw),
                _mm256_set1_pd(4.6566128752457969E-10));
            _mm256_storeu_pd(out, d);
            return;
#elif defined(__wasm_simd128__)
            const v128_t raw = wasm_v128_load(seedArray + pos);
            pos += 4;
            const v128_t scale = wasm_f64x2_splat(4.6566128752457969E-10);
            wasm_v128_store(out, wasm_f64x2_mul(
                wasm_f64x2_convert_low_i32x4(raw), scale));
            wasm_v128_store(out + 2, wasm_f64x2_mul(
                wasm_f64x2_convert_low_i32x4(
                    wasm_i32x4_shuffle(raw, raw, 2, 3, 2, 3)),
                scale));
            return;
#endif
        }
#endif
        out[0] = sample();
        out[1] = sample();
        out[2] = sample();
        out[3] = sample();
    }

    // Fetches 3 consecutive nextDouble() values in one SIMD conversion when
    // they lie inside the current 55-sample block (slot 55 is initialized padding).
    inline void nextDouble3(double out[3]) {
#if !defined(DSP_ENABLE_INSTRUMENTATION)
        if (pos <= 52) {
#if defined(__AVX2__)
            const __m128i raw = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(seedArray + pos));
            pos += 3;
            alignas(32) double tmp[4];
            _mm256_store_pd(tmp, _mm256_mul_pd(
                _mm256_cvtepi32_pd(raw),
                _mm256_set1_pd(4.6566128752457969E-10)));
            out[0] = tmp[0];
            out[1] = tmp[1];
            out[2] = tmp[2];
            return;
#elif defined(__wasm_simd128__)
            const v128_t raw = wasm_v128_load(seedArray + pos);
            pos += 3;
            const v128_t scale = wasm_f64x2_splat(4.6566128752457969E-10);
            wasm_v128_store(out, wasm_f64x2_mul(
                wasm_f64x2_convert_low_i32x4(raw), scale));
            out[2] = static_cast<double>(wasm_i32x4_extract_lane(raw, 2)) *
                     4.6566128752457969E-10;
            return;
#endif
        }
#endif
        out[0] = sample();
        out[1] = sample();
        out[2] = sample();
    }
};

}
