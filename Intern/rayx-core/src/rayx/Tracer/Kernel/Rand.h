/**
 *  @file
 *  @brief Counter based rng for the kernel.
 *
 *  TODO: investigate a device level rng instead of rolling our own -- check whether alpaka offers
 *  one we can use, possibly only after we upgrade alpaka.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <cstdint>

// TODO: include onlt required for RandCounter. investigate whether we can remove this include and define RandCounter somewhere else.
#include "rayx/Rays.h"


namespace rayx::detail {

/*
 * Title: "Squares: A Fast Counter-Based RNG"
 * Author: Bernard Widynski
 * Date: November 24, 2020
 * URL: https://arxiv.org/pdf/2004.06278.pdf
 */

/// generates 64-Bit random integers
ALPAKA_FN_ACC RandCounter squares64(RandCounter& ctr);

/// generates uniformly distributed doubles between 0 and 1 from one 64-Bit random integer
ALPAKA_FN_ACC double squaresDoubleRNG(RandCounter& ctr);

/// creates (via the Box-Muller transform) a normal distributed double with mean mu and standard
/// deviation sigma
ALPAKA_FN_ACC double squaresNormalRNG(RandCounter& ctr, double mu, double sigma);

// TODO: maybe use alpaka random number generator instead of rolling our own. investigate whether alpaka offers one we can use, possibly only after we upgrade alpaka.
struct Rand {
    Rand() noexcept {}

    Rand(const Rand&)            = delete;
    Rand(Rand&&)                 = default;
    Rand& operator=(const Rand&) = delete;
    Rand& operator=(Rand&&)      = default;

    ALPAKA_FN_ACC
    explicit Rand(const RandCounter ctr) noexcept : counter(ctr) {}

    // TODO: GenerateRaysKernel passes TraceParams::seed, which is a uint64_t, into the double
    // parameter below. decide whether the seed is a counter or a fraction and make both ends agree.
    ALPAKA_FN_ACC
    explicit Rand(const int rayPathIndex, const int numRaysTotal, const double randomSeed) noexcept {
        // ray specific "seed" for random numbers -> every ray has a different starting value for the
        // counter that creates the random number
        const RandCounter MAX_UINT64   = ~(static_cast<RandCounter>(0));
        const double MAX_UINT64_DOUBLE = 18446744073709551616.0;
        RandCounter workerCounterNum   = MAX_UINT64 / static_cast<RandCounter>(numRaysTotal);
        counter                        = rayPathIndex * workerCounterNum + static_cast<RandCounter>(randomSeed * MAX_UINT64_DOUBLE);
    }

    ALPAKA_FN_ACC
    uint64_t randomInt() { return squares64(counter); }

    // TODO: review this function. does the combination of int and uint work as intended?
    ALPAKA_FN_ACC
    int randomIntInRange(const int min_inclusive, const int max_exclusive) {
        return min_inclusive + static_cast<int>(squares64(counter) % static_cast<RandCounter>(max_exclusive - min_inclusive));
    }

    ALPAKA_FN_ACC
    double randomDouble() { return squaresDoubleRNG(counter); }

    ALPAKA_FN_ACC
    double randomDoubleInRange(const double min, const double max) { return min + randomDouble() * (max - min); }

    ALPAKA_FN_ACC
    double randomDoubleNormalDistributed(double mu, double sigma) { return squaresNormalRNG(counter, mu, sigma); }

    RandCounter counter;
};

}  // namespace rayx::detail
