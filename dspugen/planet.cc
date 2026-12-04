/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#include "planet.hh"

#include "star.hh"
#include "galaxy.hh"
#include "protoset.hh"
#include "util/dotnet35random.hh"
#include "util/maths.hh"
#include "util/mempool.hh"
#include "util/instrumentation.hh"

#include <algorithm>
#include <cstring>

namespace dspugen {

// Mono evaluates a managed float expression in double and narrows once, where
// the reference stores into a float32 location.
static constexpr double dbl(float value) { return static_cast<double>(value); }
static constexpr float flt(double value) { return static_cast<float>(value); }

static thread_local util::MemPool<Planet> *ppool;

static constexpr float OrbitRadiusFactor[17] = {
    0.0f, 0.4f, 0.7f, 1.0f, 1.4f, 1.9f, 2.5f, 3.3f, 4.3f, 5.5f,
    6.9f, 8.4f, 10.0f, 11.7f, 13.5f, 15.4f, 17.5f
};

void Planet::initThread() {
    ppool = new util::MemPool<Planet>();
}

void Planet::releaseThread() {
    delete ppool;
}

void Planet::release() {
    ppool->release(this);
}

void Planet::reset() {
    id = 0;
    index = 0;
    number = 0;
    seed = 0;
    galaxy = nullptr;
    star = nullptr;
    type = EPlanetType::None;
    singularity = 0;
    theme = 0;
    algoId = 0;
    orbitAround = 0;
    orbitAroundPlanet = nullptr;
    orbitIndex = 0;
    orbitRadius = 1.0f;
    radius = 200.0f;
    scale = 1.0f;
    habitableBias = 0.0f;
    sunDistance = 0.0f;
    temperatureBias = 0.0f;
    luminosity = 0.0f;
    gasItems.clear();
    gasSpeeds.clear();
    std::memset(veinSpot, 0, sizeof(veinSpot));
    themeSeed = 0;
    orbitInclination = 0.0f;
    orbitalPeriod = 3600.0;
    orbitLongitude = 0.0f;
    orbitPhase = 0.0f;
    obliquity = 0.0f;
    rotationPeriod = 480.0;
    rotationPhase = 0.0f;
    modX = 0.0;
    modY = 0.0;
    waterHeight = 0.0f;
    waterItemId = 0;
    // Keep veinAmountData allocated for reuse across pooled planets;
    // veinAmountResult == NotGenerated already hides stale data.
    veinTerrainDigest = {};
    veinTerrainDigestReady = false;
    veinAmountResult = VeinAmountGenerationResult::NotGenerated;
}

const VeinAmountSummary *Planet::veinAmountSummary() const {
    return veinAmountResult == VeinAmountGenerationResult::Generated
               ? veinAmountData.get()
               : nullptr;
}

VeinAmountGenerationResult Planet::ensureVeinAmounts(
    bool includeTerrainDigest) {
    if (veinAmountResult != VeinAmountGenerationResult::NotGenerated &&
        (!includeTerrainDigest || veinTerrainDigestReady))
        return veinAmountResult;
    if (!veinAmountData)
        veinAmountData = std::make_unique<VeinAmountSummary>();
    veinAmountResult =
        generateVeinAmountSummary(*this, *veinAmountData, veinTerrainDigest,
                                  includeTerrainDigest);
    veinTerrainDigestReady = includeTerrainDigest &&
        veinAmountResult == VeinAmountGenerationResult::Generated;
    return veinAmountResult;
}

Planet *Planet::create(Star *star, int index, int orbitAround, int orbitIndex, int number,
                       bool gasGiant, int infoSeed, int genSeed) {
    DSP_INSTRUMENT(++util::instrumentation::local().planetsCreated);
    auto planet = ppool->alloc();
    util::DotNet35Random dotNet35Random(infoSeed);
    auto *galaxy = star->galaxy;
    planet->index = index;
    planet->galaxy = galaxy;
    planet->star = star;
    planet->seed = genSeed;
/*
    planet->infoSeed = infoSeed;
*/
    planet->orbitAround = orbitAround;
    planet->orbitIndex = orbitIndex;
    planet->number = number;
    planet->id = star->id * 100 + index + 1;
    if (orbitAround > 0) {
        auto planetCount = static_cast<int>(star->planets.size());
        for (auto j = 0; j < planetCount; j++)
            if (orbitAround == star->planets[j]->number && star->planets[j]->orbitAround == 0) {
                planet->orbitAroundPlanet = star->planets[j];
                if (orbitIndex > 1)
                    planet->orbitAroundPlanet->singularity |= EPlanetSingularity::MultipleSatellites;
                break;
            }
    }
    auto num2 = dotNet35Random.nextDouble();
    auto num3 = dotNet35Random.nextDouble();
    auto num4 = dotNet35Random.nextDouble();
    auto num5 = dotNet35Random.nextDouble();
    auto num6 = dotNet35Random.nextDouble();
    auto num7 = dotNet35Random.nextDouble();
    auto num8 = dotNet35Random.nextDouble();
    auto num9 = dotNet35Random.nextDouble();
    auto num10 = dotNet35Random.nextDouble();
    auto num11 = dotNet35Random.nextDouble();
    auto num12 = dotNet35Random.nextDouble();
    auto num13 = dotNet35Random.nextDouble();
    auto rand = dotNet35Random.nextDouble();
    auto num14 = dotNet35Random.nextDouble();
    auto rand2 = dotNet35Random.nextDouble();
    auto rand3 = dotNet35Random.nextDouble();
    auto rand4 = dotNet35Random.nextDouble();
    auto themeSeed = dotNet35Random.next();
    auto num15 = util::mathfPow(1.2f, float(num2 * (num3 - 0.5) * 0.5));
    float num16;
    if (orbitAround == 0) {
        num16 = OrbitRadiusFactor[orbitIndex] * star->orbitScaler;
        auto num17 = flt((dbl(num15) - 1.0) / dbl(std::max(1.0f, num16)) + 1.0);
        num16 *= num17;
    } else {
        // The reference stores this whole chain straight into the float32 local,
        // so every product and the sum stay in double and round exactly once.
        num16 = flt(((1600.0 * dbl(float(orbitIndex)) + 200.0) *
                     dbl(util::mathfPow(star->orbitScaler, 0.3f)) *
                     dbl(util::lerp(num15, 1.0f, 0.5f)) +
                     dbl(planet->orbitAroundPlanet->realRadius())) / 40000.0);
    }

    planet->orbitRadius = num16;
    planet->orbitInclination = static_cast<float>(num4 * 16.0 - 8.0);
    if (orbitAround > 0) planet->orbitInclination *= 2.2f;
    planet->orbitLongitude = static_cast<float>(num5 * 360.0);
    if (star->type >= EStarType::NeutronStar) {
        if (planet->orbitInclination > 0.0f)
            planet->orbitInclination += 3.0f;
        else
            planet->orbitInclination -= 3.0f;
    }

    planet->orbitalPeriod = std::sqrt(
        39.478417604357432 * num16 * num16 * num16 /
        (planet->orbitAroundPlanet == nullptr
             ? 1.3538551990520382E-06 * star->mass
             : 1.0830842106853677E-08));
    planet->orbitPhase = static_cast<float>(num6 * 360.0);
    if (num14 < 0.039999999105930328) {
        planet->obliquity = static_cast<float>(num7 * (num8 - 0.5) * 39.9);
        if (planet->obliquity < 0.0f)
            planet->obliquity -= 70.0f;
        else
            planet->obliquity += 70.0f;
        planet->singularity |= EPlanetSingularity::LaySide;
    } else if (num14 < 0.10000000149011612) {
        planet->obliquity = static_cast<float>(num7 * (num8 - 0.5) * 80.0);
        if (planet->obliquity < 0.0f)
            planet->obliquity -= 30.0f;
        else
            planet->obliquity += 30.0f;
    } else {
        planet->obliquity = static_cast<float>(num7 * (num8 - 0.5) * 60.0);
    }

    planet->rotationPeriod = (num9 * num10 * 1000.0 + 400.0) *
        // Mathf.Pow, i.e. (float)Math.Pow(double, double). Calling powf instead
        // double-rounds differently and flips one planet per 62,541.
        (orbitAround == 0 ? util::mathfPow(num16, 0.25f) : 1.0f) *
        (gasGiant ? 0.2f : 1.0f);
    if (!gasGiant) {
        if (star->type == EStarType::WhiteDwarf)
            planet->rotationPeriod *= 0.5;
        else if (star->type == EStarType::NeutronStar)
            planet->rotationPeriod *= 0.20000000298023224;
        else if (star->type == EStarType::BlackHole) planet->rotationPeriod *= 0.15000000596046448;
    }

    planet->rotationPhase = static_cast<float>(num11 * 360.0);
    planet->sunDistance =
        orbitAround == 0 ? planet->orbitRadius : planet->orbitAroundPlanet->orbitRadius;
    planet->scale = 1.0f;
    auto num18 = orbitAround == 0 ? planet->orbitalPeriod : planet->orbitAroundPlanet->orbitalPeriod;
    planet->rotationPeriod = 1.0 / (1.0 / num18 + 1.0 / planet->rotationPeriod);
    if (orbitAround == 0 && orbitIndex <= 4 && !gasGiant) {
        if (num14 > 0.95999997854232788) {
            planet->obliquity *= 0.01f;
            planet->rotationPeriod = planet->orbitalPeriod;
            planet->singularity |= EPlanetSingularity::TidalLocked;
        } else if (num14 > 0.93000000715255737) {
            planet->obliquity *= 0.1f;
            planet->rotationPeriod = planet->orbitalPeriod * 0.5;
            planet->singularity |= EPlanetSingularity::TidalLocked2;
        } else if (num14 > 0.89999997615814209) {
            planet->obliquity *= 0.2f;
            planet->rotationPeriod = planet->orbitalPeriod * 0.25;
            planet->singularity |= EPlanetSingularity::TidalLocked4;
        }
    }

    if (num14 > 0.85 && num14 <= 0.9) {
        planet->rotationPeriod = 0.0 - planet->rotationPeriod;
        planet->singularity |= EPlanetSingularity::ClockwiseRotate;
    }

    auto habitableRadius = star->habitableRadius;
    if (gasGiant) {
        planet->type = EPlanetType::Gas;
        planet->radius = 80.0f;
        planet->scale = 10.0f;
        planet->habitableBias = 100.0f;
    } else {
        auto num19 = galaxy->habitableTarget;
        if (num19 == 0.0f) {
            num19 = std::ceil(galaxy->starCount * 0.29f);
            if (num19 < 11.0f) num19 = 11.0f;
            galaxy->habitableTarget = num19;
        }
        auto num20 = num19 - static_cast<float>(galaxy->HabitableCount);
        auto num21 = static_cast<float>(galaxy->starCount - star->index);
        auto sunDistance = planet->sunDistance;
        auto num22 = 1000.0f;
        auto num23 = 1000.0f;
        if (habitableRadius > 0.0f && sunDistance > 0.0f) {
            num23 = sunDistance / habitableRadius;
            num22 = std::abs(util::mathfLog(num23));
        }

        auto num24 = std::clamp(star->habitableRadiusSqrt, 1.0f, 2.0f) - 0.04f;
        auto a = num20 / num21;
        a = util::lerp(a, 0.35f, 0.5f);
        a = std::clamp(a, 0.08f, 0.8f);
        planet->habitableBias = num22 * num24;
        // Mono widens both float32 constants before the divide; using the true
        // double literals 1.2 / 0.2 here is wrong and mismatches 81% of planets.
        planet->temperatureBias = flt(dbl(1.2f) / (dbl(num23) + dbl(0.2f)) - 1.0);

        auto f = util::clamp01(planet->habitableBias / a);
        auto p = a * 10.0f;
        f = util::mathfPow(f, p);
        if (num12 > f && star->index > 0 ||
            planet->orbitAround > 0 && planet->orbitIndex == 1 && star->index == 0) {
            planet->type = EPlanetType::Ocean;
            galaxy->HabitableCount++;
        } else if (num23 < 0.833333f) {
            auto num25 = std::max(0.15f, num23 * 2.5f - 0.85f);
            planet->type = num13 < num25 ? EPlanetType::Desert : EPlanetType::Vocano;
        } else if (num23 < 1.2f) {
            planet->type = EPlanetType::Desert;
        } else {
            auto num26 = 0.9f / num23 - 0.1f;
            planet->type = num13 < num26 ? EPlanetType::Desert : EPlanetType::Ice;
        }

        planet->radius = 200.0f;
    }

/*
    if (planet->type != EPlanetType::Gas && planet->type != EPlanetType::None) {
        planet->precision = 200;
        planet->segment = 5;
    } else {
        planet->precision = 64;
        planet->segment = 2;
    }
*/

    planet->luminosity = util::mathfPow(planet->star->lightBalanceRadius / (planet->sunDistance + 0.01f), 0.6f);
    if (planet->luminosity > 1.0f) {
        planet->luminosity = util::mathfLog(planet->luminosity) + 1.0f;
        planet->luminosity = util::mathfLog(planet->luminosity) + 1.0f;
        planet->luminosity = util::mathfLog(planet->luminosity) + 1.0f;
    }

    planet->luminosity = util::mathfRound(planet->luminosity * 100.0f) / 100.0f;
    const auto *themeProto = planet->setPlanetTheme(rand, rand2, rand3, rand4, themeSeed);
    planet->generateVeins(themeProto);
    return planet;
}

void Planet::generateGas() {
    if (type != EPlanetType::Gas || !gasItems.empty()) return;
    const auto *themeProto4 = themeProtoSet.select(theme);
    auto num3 = static_cast<int>(themeProto4->gasSpeeds.size());
    gasItems = themeProto4->gasItems;
    gasSpeeds.resize(num3);
/*
    gasHeatValues.resize(num2);
*/
    auto resourceCoef = star->updateResourceCoef();
/*
    auto num4 = 0.0;
    */
    util::DotNet35Random dotNet35Random(themeSeed);
    float resourceScale = util::mathfPow(resourceCoef, 0.3f);
    for (auto num5 = 0; num5 < num3; num5++) {
        DSP_INSTRUMENT(++util::instrumentation::local().gasEntriesGenerated);
        auto speed = themeProto4->gasSpeeds[num5];
        // num6 *= (float)rand * 0.19090915f + 0.9090909f: the whole right-hand
        // side and the multiply stay in double and round once into num6.
        // The reference's `num6 *= gasCoef` is omitted: gasCoef is 1f, so the
        // multiply is exact.
        speed = flt(dbl(speed) *
                    (dbl(float(dotNet35Random.nextDouble())) * dbl(0.19090915f) + dbl(0.9090909f)));
        gasSpeeds[num5] = flt(dbl(speed) * dbl(resourceScale));
/*
        auto *itemProto = itemProtoSet.select(gasItems[num5]);
        gasHeatValues[num5] = itemProto->heatValue;
        num4 += gasHeatValues[num5] * gasSpeeds[num5];
*/
    }

/*
    gasTotalHeat = num4;
*/
}

const ThemeProto *Planet::setPlanetTheme(double rand1, double rand2, double rand3, double rand4, int thmSeed) {
    int stackThemes[64];
    std::vector<int> heapThemes;
    int *tmpThemeData = stackThemes;
    int tmpThemeCount = 0;
    const bool useStack = themeProtoSet.dataArray.size() <= 64;
    if (!useStack) heapThemes.reserve(themeProtoSet.dataArray.size());
    auto pushTheme = [&](int themeId) {
        if (useStack) {
            tmpThemeData[tmpThemeCount++] = themeId;
        } else {
            heapThemes.emplace_back(themeId);
            tmpThemeData = heapThemes.data();
            tmpThemeCount = static_cast<int>(heapThemes.size());
        }
    };
    this->themeSeed = thmSeed;
    const auto &candidates = star->index == 0 && type == EPlanetType::Ocean
                             ? themeProtoSet.birthCandidates()
                             : themeProtoSet.candidates(star->index == 0, static_cast<int>(type));
    for (auto candidate: candidates) {
        DSP_INSTRUMENT(++util::instrumentation::local().themeRowsExamined);
        const auto &themeProto = themeProtoSet.dataArray[static_cast<std::size_t>(candidate)];
        auto flag = false;
        if (star->index == 0 && type == EPlanetType::Ocean) {
            if (themeProto.distribute == EThemeDistribute::Birth) flag = true;
        } else {
            bool flag2 = themeProto.temperature * temperatureBias >= -0.1f;
            if (std::abs(themeProto.temperature) < 0.5f && themeProto.planetType == static_cast<int>(EPlanetType::Desert)) {
                flag2 = std::abs(temperatureBias) < std::abs(themeProto.temperature) + 0.1f;
            }
            if (themeProto.planetType == static_cast<int>(type) && flag2) {
                if (star->index == 0) {
                    if (themeProto.distribute == EThemeDistribute::Default) {
                        flag = true;
                    }
                } else if (themeProto.distribute == EThemeDistribute::Default || themeProto.distribute == EThemeDistribute::Interstellar) {
                    flag = true;
                }
            }
        }

        if (flag)
            for (auto j = 0; j < index; j++)
                if (star->planets[j]->theme == themeProto.id) {
                    flag = false;
                    break;
                }

        if (flag) pushTheme(themeProto.id);
    }

    if (tmpThemeCount == 0)
        for (auto candidate: themeProtoSet.desertCandidates()) {
            DSP_INSTRUMENT(++util::instrumentation::local().themeRowsExamined);
            const auto &themeProto2 = themeProtoSet.dataArray[static_cast<std::size_t>(candidate)];
            auto flag2 = themeProto2.planetType == static_cast<int>(EPlanetType::Desert);
            if (flag2)
                for (auto l = 0; l < index; l++)
                    if (star->planets[l]->theme == themeProto2.id) {
                        flag2 = false;
                        break;
                    }

            if (flag2) pushTheme(themeProto2.id);
        }

    if (tmpThemeCount == 0)
        for (auto candidate: themeProtoSet.desertCandidates()) {
            DSP_INSTRUMENT(++util::instrumentation::local().themeRowsExamined);
            const auto &themeProto3 = themeProtoSet.dataArray[static_cast<std::size_t>(candidate)];
            if (themeProto3.planetType == static_cast<int>(EPlanetType::Desert)) pushTheme(themeProto3.id);
        }

    theme = tmpThemeData[static_cast<int>(rand1 * tmpThemeCount) % tmpThemeCount];
    const auto *themeProto4 = themeProtoSet.select(theme);
    algoId = 0;
    if (themeProto4 != nullptr && !themeProto4->algos.empty()) {
        auto count = static_cast<int>(themeProto4->algos.size());
        algoId = themeProto4->algos[static_cast<int>(rand2 * count) % count];
        modX = themeProto4->modX.x + rand3 * (themeProto4->modX.y - themeProto4->modX.x);
        modY = themeProto4->modY.x + rand4 * (themeProto4->modY.y - themeProto4->modY.x);
    }

    if (themeProto4 == nullptr) return nullptr;
    type = static_cast<EPlanetType>(themeProto4->planetType);
    // UniverseGen scans only the birth star's planets, in index order, and keeps
    // the first Birth-distribute theme it finds.  Planets are created in index
    // order, so first-assignment-wins reproduces that.  Both guards matter: the
    // theme filter currently makes Birth reachable only on star 0, and the
    // snapshot currently holds exactly one Birth theme, but neither is a
    // property this code should depend on.
    if (themeProto4->distribute == EThemeDistribute::Birth &&
        star->index == 0 && galaxy->birthPlanetId == 0)
        galaxy->birthPlanetId = id;
    waterHeight = themeProto4->waterHeight;
    waterItemId = themeProto4->waterItemId;
    return themeProto4;
}

void Planet::generateVeins(const ThemeProto *themeProto) {
    if (algoId >= 1 && algoId <= 14) {
        if (themeProto == nullptr) themeProto = themeProtoSet.select(theme);
        if (themeProto == nullptr) return;
        memcpy(&veinSpot[1], &themeProto->veinSpot[0], sizeof(int) * std::min(14, static_cast<int>(themeProto->veinSpot.size())));

        const bool hasStarBonus =
            star->type == EStarType::WhiteDwarf ||
            star->type == EStarType::NeutronStar ||
            star->type == EStarType::BlackHole;
        const auto rareVeinsSize = static_cast<int>(themeProto->rareVeins.size());
        if (!hasStarBonus && rareVeinsSize == 0) return;

        util::DotNet35Random dotNet35Random(seed);
        dotNet35Random.next();
        dotNet35Random.next();
        dotNet35Random.next();
        dotNet35Random.next();
        dotNet35Random.next();

        dotNet35Random.next();
        // => util::DotNet35Random dotNet35Random2(dotNet35Random.next());

        auto p = 1.0f;
        auto spectr = star->spectr;
        switch (star->type) {
            case EStarType::MainSeqStar:
                switch (spectr) {
                    case ESpectrType::M:
                        p = 2.5f;
                        break;
                    case ESpectrType::K:
                        p = 1.0f;
                        break;
                    case ESpectrType::G:
                        p = 0.7f;
                        break;
                    case ESpectrType::F:
                        p = 0.6f;
                        break;
                    case ESpectrType::A:
                        p = 1.0f;
                        break;
                    case ESpectrType::B:
                        p = 0.4f;
                        break;
                    case ESpectrType::O:
                        p = 1.6f;
                        break;
                    default:
                        break;
                }

                break;
            case EStarType::GiantStar:
                p = 2.5f;
                break;
            case EStarType::WhiteDwarf: {
                p = 3.5f;
                veinSpot[9] += 2;
                for (auto j = 1; j < 12; j++) {
                    if (dotNet35Random.nextDouble() >= 0.44999998807907104) break;
                    veinSpot[9]++;
                }

                veinSpot[10] += 2;
                for (auto k = 1; k < 12; k++) {
                    if (dotNet35Random.nextDouble() >= 0.44999998807907104) break;
                    veinSpot[10]++;
                }

                veinSpot[12]++;
                for (auto l = 1; l < 12; l++) {
                    if (dotNet35Random.nextDouble() >= 0.5) break;
                    veinSpot[12]++;
                }

                break;
            }
            case EStarType::NeutronStar: {
                p = 4.5f;
                veinSpot[14]++;
                for (auto m = 1; m < 12; m++) {
                    if (dotNet35Random.nextDouble() >= 0.64999997615814209) break;
                    veinSpot[14]++;
                }
                break;
            }
            case EStarType::BlackHole: {
                p = 5.0f;
                veinSpot[14]++;
                for (auto i = 1; i < 12; i++) {
                    if (dotNet35Random.nextDouble() >= 0.64999997615814209) break;
                    veinSpot[14]++;
                }
                break;
            }
        }

        for (auto n = 0; n < rareVeinsSize; n++) {
            const auto baseOffset = static_cast<std::size_t>(n) * 4;
            if (baseOffset + 2 >= themeProto->rareSettings.size()) break;
            DSP_INSTRUMENT(++util::instrumentation::local().rareVeinRolls);
            auto num2 = themeProto->rareVeins[n];
            auto num3 = themeProto->rareSettings[star->index == 0 ? baseOffset : (baseOffset + 1)];
            auto num4 = themeProto->rareSettings[baseOffset + 2];
            num3 = 1.0f - util::mathfPow(1.0f - num3, p);
            if (dotNet35Random.nextDouble() >= double(num3)) continue;
            const bool tracked = num2 > 0 && num2 < 15;
            if (tracked) veinSpot[num2]++;
            for (auto num7 = 1; num7 < 12; num7++) {
                if (dotNet35Random.nextDouble() >= double(num4)) break;
                if (tracked) veinSpot[num2]++;
            }
        }
    }
}

}
