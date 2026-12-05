add_project(dspugen STATIC
    galaxy.cc galaxy.hh
    star.cc star.hh
    planet.cc planet.hh
    vein/vein_amounts.hh vein/vein_amounts.cc
    terrain/simplex_noise.cc terrain/simplex_noise.hh
    terrain/unity_math.cc terrain/unity_math.hh
    terrain/ucrt_trig.cc terrain/ucrt_trig.hh
    terrain/planet_raw_data.cc terrain/planet_raw_data.hh
    terrain/planet_algorithm.cc terrain/planet_algorithm.hh
    terrain/planet_geometry.cc terrain/planet_geometry.hh
    protoset.cc protoset.hh
    namegen.cc namegen.hh
    settings.hh
    vectors.hh
    util/dotnet35random.cc util/dotnet35random.hh
    util/instrumentation.cc util/instrumentation.hh
    util/maths.hh util/mempool.hh
    LANGUAGES CXX
    FOLDER "lib"
)

add_subdirectory(fmt)

target_include_directories(dspugen PUBLIC .)
target_link_libraries(dspugen fmt::fmt)
target_compile_features(dspugen PUBLIC cxx_std_17)

if(DSP_ENABLE_INSTRUMENTATION)
    target_compile_definitions(dspugen PUBLIC DSP_ENABLE_INSTRUMENTATION=1)
endif()

# PUBLIC, not PRIVATE: util/maths.hh and vectors.hh are inline headers, so every
# consumer compiles parity-sensitive arithmetic into its own translation unit and
# needs the same strict floating-point contract. Plugins do not link dspugen; they
# get these options from dsp_plugin_abi in cli/CMakeLists.txt.
if(EMSCRIPTEN)
    # Fixed-width WASM SIMD128 is IEEE-754 deterministic (do not enable relaxed-simd).
    target_compile_options(dspugen PUBLIC -fno-fast-math -ffp-contract=off -msimd128)
elseif(MSVC)
    target_compile_options(dspugen PUBLIC /fp:strict /arch:AVX2)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # -mavx2 without -mfma, paired with -ffp-contract=off, preserves exact rounding.
    target_compile_options(dspugen PUBLIC -fno-fast-math -ffp-contract=off -mavx2)
endif()
