/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#pragma once

#include "star.hh"
#include "vein/vein_amounts.hh"
#include <cstddef>
#include <string>
#include <vector>

namespace dspugen {

enum : int {
    DefaultAlgoVersion = 20200403,
};

class Galaxy {
public:
    static constexpr double AU = 40000.0;
    static constexpr double LY = 2400000.0;

    static Galaxy *create(int algoVersion, int galaxySeed, int starCount);
    static int GeneratePoses(int algoVersion, int galaxySeed, int starCount, std::vector<VectorLF3>& poses);

public:
    static void initThread();
    static void releaseThread();

    ~Galaxy();
    void release();
    void reset();
    void ensureAllPlanets();
    void ensureAllGas();
    // Never throws; reachable from the plugin C ABI.  Stops at the first planet
    // that cannot produce a summary and reports which one it was.
    VeinAmountBatchResult ensureAllVeinAmounts(
        bool includeTerrainDigest = false);
    int birthStarId = 0;
    int HabitableCount = 0;
    int seed = 0;
    int starCount = 0;
    float habitableTarget = 0.0f;

    std::vector<Star *> stars;

    // Hashes of the star names assigned so far, in the same order as `stars`, so entry i
    // belongs to stars[i]. NameGen scans this instead of comparing the candidate against
    // every existing name, which turns the uniqueness retry loop from O(S) string
    // comparisons per candidate into O(S) integer comparisons. Appended after the
    // existing members because plugins inline this header.
    std::vector<std::size_t> starNameHashes;

    // Exact birth-planet identity used by the opt-in terrain/vein path.  This
    // must remain after the historical plugin-visible members.
    int birthPlanetId = 0;

    // True when some already-created star carries this exact name. Hash equality is only
    // a filter: the real name is compared on a hit, so a hash collision cannot change
    // which candidate NameGen accepts.
    [[nodiscard]] bool hasStarName(const std::string &name) const;
    void addStarName(const std::string &name);
    // Combined check-and-insert that hashes `name` once; returns true if added.
    bool tryAddStarName(const std::string &name);

    [[nodiscard]] inline Star *starById(int starId) const {
        auto num = starId - 1;
        if (num < 0 || num >= stars.size()) return nullptr;
        return stars[num];
    }

    [[nodiscard]] inline Planet *planetById(int planetId) const {
        auto num = planetId / 100 - 1;
        auto num2 = planetId % 100 - 1;
        if (num < 0 || num >= stars.size()) return nullptr;
        auto star = stars[num];
        if (!star) return nullptr;
        if (num2 < 0 || num2 >= star->planets.size()) return nullptr;
        return star->planets[num2];
    }
};

}
