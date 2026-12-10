#include "rayx/detail/Tracer/Kernel/Rng.h"

#include <glm/glm.hpp>

#include "rayx/detail/Tracer/Kernel/Constants.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail {

namespace {

//////////////////////////////////////////////////////////////
// the engine
//////////////////////////////////////////////////////////////

/*
 * Title: "Squares: A Fast Counter-Based RNG"
 * Author: Bernard Widynski
 * Date: November 24, 2020
 * URL: https://arxiv.org/pdf/2004.06278.pdf
 *
 * TODO: switch to splitmix64 (the counter times an odd constant, then its finalizer). It is counter based as well, so
 * nothing about how rays get their streams changes, takes two 64 bit multiplies per number instead of about five --
 * which matters on gpus, that emulate 64 bit multiplies -- and is the better studied of the two. Changes every number
 * drawn for a given seed.
 */

constexpr RngCtr RNG_KEY = (RngCtr(0xc8e4fd15) << 32) | RngCtr(0x4ce32f6d);

/// the 64 bit number at `ctr`, which is advanced by one
ALPAKA_FN_ACC RngCtr squares64(RngCtr& ctr) {
    RngCtr x, y, z, t;
    y = x = ctr * RNG_KEY;
    z     = y + RNG_KEY;
    ctr++;

    x = x * x + y;
    x = (x >> 32) | (x << 32); /* round 1 */
    x = x * x + z;
    x = (x >> 32) | (x << 32); /* round 2 */
    x = x * x + y;
    x = (x >> 32) | (x << 32); /* round 3 */
    t = x = (x * x + z);
    x     = (x >> 32) | (x << 32); /* round 4 */
    return t ^ ((x * x + y) >> 32);
}

//////////////////////////////////////////////////////////////
// helpers
//////////////////////////////////////////////////////////////

/// the high half of the 128 bit product a * b; `lo` receives the low half
ALPAKA_FN_ACC uint64_t mulWide64(const uint64_t a, const uint64_t b, uint64_t& lo) {
    lo = a * b;
#if defined(__CUDA_ARCH__) || defined(__HIP_DEVICE_COMPILE__)
    return __umul64hi(a, b);
#else
    __extension__ using UInt128 = unsigned __int128;  // a gcc and clang extension; __extension__ keeps -Wpedantic quiet
    return static_cast<uint64_t>((static_cast<UInt128>(a) * b) >> 64);
#endif
}

/// sqrt(2π): below this window width, in standard deviations, a uniform proposal accepts more often than a normal one
constexpr double UNIFORM_PROPOSAL_MAX_WIDTH = 2.5066282746310002;

}  // namespace

//////////////////////////////////////////////////////////////
// integers
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC uint64_t Rng::nextUInt64() { return squares64(counter); }

// Lemire's multiply and shift: the high half of number * span is uniform once the few low halves that would favour some
// results are rejected. "Fast Random Integer Generation in an Interval", ACM TOMACS 29 (2019).
ALPAKA_FN_ACC uint64_t Rng::nextUInt64(const uint64_t min, const uint64_t max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextUInt64: min must not exceed max");
    const uint64_t span = max - min;
    if (span == ~uint64_t(0)) return nextUInt64();  // the whole range
    const uint64_t n = span + 1;

    uint64_t lo;
    uint64_t hi = mulWide64(nextUInt64(), n, lo);
    if (lo < n) {
        const uint64_t threshold = (uint64_t(0) - n) % n;
        while (lo < threshold) hi = mulWide64(nextUInt64(), n, lo);
    }
    return min + hi;
}

ALPAKA_FN_ACC uint32_t Rng::nextUInt32() { return static_cast<uint32_t>(nextUInt64() >> 32); }

ALPAKA_FN_ACC uint32_t Rng::nextUInt32(const uint32_t min, const uint32_t max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextUInt32: min must not exceed max");
    const uint32_t span = max - min;
    if (span == ~uint32_t(0)) return nextUInt32();  // the whole range
    const uint32_t n = span + 1;

    uint64_t m  = uint64_t(nextUInt32()) * n;
    uint32_t lo = static_cast<uint32_t>(m);
    if (lo < n) {
        const uint32_t threshold = (uint32_t(0) - n) % n;
        while (lo < threshold) {
            m  = uint64_t(nextUInt32()) * n;
            lo = static_cast<uint32_t>(m);
        }
    }
    return min + static_cast<uint32_t>(m >> 32);
}

// signed ranges are shifted into unsigned ones and back, in two's complement, which C++20 makes well defined
ALPAKA_FN_ACC int64_t Rng::nextInt64() { return static_cast<int64_t>(nextUInt64()); }

ALPAKA_FN_ACC int64_t Rng::nextInt64(const int64_t min, const int64_t max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextInt64: min must not exceed max");
    const uint64_t span = static_cast<uint64_t>(max) - static_cast<uint64_t>(min);
    return static_cast<int64_t>(static_cast<uint64_t>(min) + nextUInt64(0, span));
}

ALPAKA_FN_ACC int32_t Rng::nextInt32() { return static_cast<int32_t>(nextUInt32()); }

ALPAKA_FN_ACC int32_t Rng::nextInt32(const int32_t min, const int32_t max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextInt32: min must not exceed max");
    const uint32_t span = static_cast<uint32_t>(max) - static_cast<uint32_t>(min);
    return static_cast<int32_t>(static_cast<uint32_t>(min) + nextUInt32(0, span));
}

//////////////////////////////////////////////////////////////
// uniform floating point
//////////////////////////////////////////////////////////////

// the top bits of one number, scaled: exactly uniform on the grid, and never 1
ALPAKA_FN_ACC double Rng::nextDouble() { return static_cast<double>(nextUInt64() >> 11) * 0x1.0p-53; }

ALPAKA_FN_ACC float Rng::nextFloat() { return static_cast<float>(nextUInt64() >> 40) * 0x1.0p-24f; }

// [0, 1) scaled onto the range; the rounding of the scaling can, rarely, give exactly max (see Rng.h)
ALPAKA_FN_ACC double Rng::nextDouble(const double min, const double max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextDouble: min must not exceed max");
    return min + (max - min) * nextDouble();
}

ALPAKA_FN_ACC float Rng::nextFloat(const float min, const float max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= max, "nextFloat: min must not exceed max");
    return min + (max - min) * nextFloat();
}

//////////////////////////////////////////////////////////////
// normal
//////////////////////////////////////////////////////////////

// Box-Muller. 1 - u lies in (0, 1], so the logarithm never sees 0
ALPAKA_FN_ACC double Rng::nextDoubleNormal(const double mean, const double stddev) {
    const double u1 = 1.0 - nextDouble();
    const double u2 = nextDouble();
    const double z  = glm::sqrt(-2.0 * glm::log(u1)) * glm::cos(2.0 * PI * u2);
    return mean + stddev * z;
}

/**
 *  By rejection from one of two proposals, each accepting at least ~49% of its draws (C. P. Robert, "Simulation of
 *  truncated normal variables", Statistics and Computing 5 (1995)). The window holds the mean, so it is
 *  - wide:   the full normal, kept if it lands in the window
 *  - narrow: uniform on the window, kept with probability exp(-z²/2)
 */
ALPAKA_FN_ACC double Rng::nextDoubleNormal(const double mean, const double stddev, const double min, const double max) {
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(min <= mean && mean <= max, "nextDoubleNormal: mean must lie in [min, max]");
    if (!(stddev > 0.0)) return mean;  // all mass sits at the mean

    // the window in standard units
    const double a = (min - mean) / stddev;
    const double b = (max - mean) / stddev;

    double z;
    if (b - a >= UNIFORM_PROPOSAL_MAX_WIDTH) {
        do z = nextDoubleNormal(0.0, 1.0);
        while (!(a <= z && z <= b));
    } else {
        do z = nextDouble(a, b);
        while (!(nextDouble() < glm::exp(-0.5 * z * z)));  // nextDouble() < 1, so z = 0 is always kept
    }

    // scaling back can round past a bound by a step
    return glm::clamp(mean + stddev * z, min, max);
}

// computed in double: the window's float bounds are exact in double, and rounding to float cannot leave them
ALPAKA_FN_ACC float Rng::nextFloatNormal(const float mean, const float stddev) { return static_cast<float>(nextDoubleNormal(mean, stddev)); }

ALPAKA_FN_ACC float Rng::nextFloatNormal(const float mean, const float stddev, const float min, const float max) {
    return static_cast<float>(nextDoubleNormal(mean, stddev, min, max));
}

}  // namespace rayx::detail
