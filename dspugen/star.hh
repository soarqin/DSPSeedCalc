/*
 * Copyright (c) 2022 Soar Qin<soarchin@gmail.com>
 *
 * Use of this source code is governed by an MIT-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/MIT.
 */

#pragma once

#include "planet.hh"
#include "vectors.hh"
#include <string>
#include <vector>
#include <memory>

namespace dspugen {

class Galaxy;

enum class EStarType {
    MainSeqStar,
    GiantStar,
    WhiteDwarf,
    NeutronStar,
    BlackHole
};

enum class ESpectrType {
    M,
    K,
    G,
    F,
    A,
    B,
    O,
    X
};

class Star {
public:
    static void initThread();
    static void releaseThread();

    ~Star();
    void release();
    void reset();

    static constexpr float kPhysicsRadiusRatio = 1200.0f;

    Galaxy *galaxy = nullptr;
    int index = 0;
    float level = 0;
    int id = 1;
    int seed = 0;

    EStarType type = EStarType::MainSeqStar;
    ESpectrType spectr = ESpectrType::M;

    float mass = 1.0f;
    float lifetime = 50.0f;
    float age = 0.0f;
    float temperature = 8500.0f;
    float luminosity = 1.0f;
    float radius = 1.0f;
    float habitableRadius = 1.0f;
    float lightBalanceRadius = 1.0f;
    float orbitScaler = 1.0f;
    float dysonRadius = 10.0f;

    VectorLF3 position;
    float color = 0.0f;
    float classFactor = 0.0f;
    float resourceCoef = 0.0f;
    float habitableRadiusSqrt = 0.0f;
/*
    float acdiskRadius;
    VectorLF3 uPosition;
    float asterBelt1OrbitIndex;
    float asterBelt2OrbitIndex;
*/
    std::vector<Planet*> planets;
    std::string name;

    // Fourth value of the generator seeded with `seed`. createStarPlanets() needs only
    // that value, and star creation already walks the same stream, so taking two extra
    // next() calls there (about 3 ns) avoids reconstructing the generator later (about
    // 67 ns). Reset with the rest of the fields; the pool reuses Star objects.
    //
    // Appended after the existing members on purpose: plugins inline this header, so
    // inserting a field earlier would shift planets and name and silently break every
    // already-built plugin DLL.
    int planetGenSeed = 0;

    static Star *createStar(Galaxy *galaxy, const VectorLF3 &pos, int id, int seed, EStarType needtype,
                                ESpectrType needSpectr = ESpectrType::X);
    static Star *createBirthStar(Galaxy *galaxy, int seed);
    void createStarPlanets();
    [[nodiscard]] const char *typeName() const;
    [[nodiscard]] inline float physicsRadius() const { return radius * kPhysicsRadiusRatio; }
    [[nodiscard]] float updateResourceCoef();

private:
    void setStarAge(double rn, double rt);
};

}
