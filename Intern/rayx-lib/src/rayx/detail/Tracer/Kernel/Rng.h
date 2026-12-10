/**
 *  @file
 *  @brief The kernel's counter based random number generator.
 *
 *  An Rng is nothing but a 64 bit counter. Every draw computes its number from the current counter value alone and
 *  then advances the counter, so the numbers a ray gets depend only on where its counter starts. That is what makes
 *  rays independent of each other, of the batch they are traced in, and of the order threads run in. The engine behind
 *  it lives in Rng.cpp and is not reachable otherwise.
 *
 *  Usage, in a kernel:
 *
 *      // host: turn the user's seed into an offset once per trace, then pass it to the kernel
 *      const RngCtr seedOffset = Rng(userSeed).nextUInt64();
 *
 *      // device: one Rng per ray, owned by the ray from then on
 *      Rng rng(rayPathIndex, numRaysTotal, seedOffset);
 *      const double angle  = rng.nextDouble(-0.1, 0.1);     // uniform in [-0.1, 0.1)
 *      const double energy = rng.nextDoubleNormal(100, 2);  // normal, mean 100, stddev 2
 *      const int32_t bin   = rng.nextInt32(0, 9);           // one of 0, 1, ..., 9
 *
 *  A ray keeps its Rng for its whole life: it is stored with the ray (the rng_ctr attribute) and restored when the ray
 *  is loaded again, so the ray continues its stream where it left off. Never create a second Rng for the same ray, and
 *  never copy one; both would hand out the same numbers twice. That is why Rng is move only.
 *
 *  Ranges:
 *  - integers are inclusive, [min, max], so that the whole range of a type can be asked for
 *  - floating point is half-open, [min, max). It is a draw from [0, 1) scaled onto the range, and that scaling rounds:
 *    very rarely, when the drawn fraction is within a rounding step of 1, the result is exactly max. min == max always
 *    gives min. The bounds must be finite.
 *  - normals take a mean and a standard deviation, and optionally a window [min, max] to truncate to
 *
 *  Nothing has a bias: integer ranges reject the draws that would make them uneven, and truncated normals reject the
 *  draws outside their window instead of clamping them. A rejecting function therefore consumes a varying amount of
 *  counter. Every function is exact for arguments that meet its preconditions. The order of range bounds, and the mean
 *  lying in a truncated normal's window, are checked by a debug assertion; any other violated precondition, and every
 *  one in release builds, gives a meaningless result.
 *
 *  How much counter a call consumes, for orientation: one step per integer or uniform draw, plus one per rejected try
 *  of a ranged integer (rare); two per normal draw, and two per try of a truncated normal (about two tries at most on
 *  average). A ray's stretch of counter is 2^64 / numRaysTotal steps long, far more than any ray uses, so the streams
 *  of different rays never overlap in practice.
 *
 *  Backends need not agree on the numbers drawn for a seed. Integers and uniform floats come out bit identical, but
 *  normals go through exp, log and cos, which differ between backends in the last bits, so a normal draw agrees only to
 *  about machine precision. Rarely, when a value lies within a rounding step of a rejection boundary, one backend
 *  accepts a try that another rejects; that ray then consumes a different amount of counter, and its later numbers
 *  differ from those of the other backend.
 *
 *  TODO: investigate a device level rng instead of rolling our own -- check whether alpaka offers one we can use,
 *  possibly only after we upgrade alpaka. This may result in different rng engines on different backends, which we probably do not want.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <cstdint>
#include <type_traits>

// pull in RngCtr
#include "rayx/detail/Rays.h"

namespace rayx::detail {

static_assert(std::is_same_v<RngCtr, uint64_t>, "RngCtr must be uint64_t for the counter based rng to work");

struct Rng {
    /**
     *  Leaves the counter uninitialized. Only meant for storage that is assigned a real Rng before its first draw,
     *  such as the Ray that loadRay default constructs and then fills. Defaulted rather than user provided, so that it
     *  is callable on the device.
     */
    Rng() = default;

    /**
     *  Move only: a copy would draw the same numbers as the original. A move copies the counter as well, so a moved
     *  from Rng must not be drawn from anymore.
     */
    Rng(const Rng&)            = delete;
    Rng(Rng&&)                 = default;
    Rng& operator=(const Rng&) = delete;
    Rng& operator=(Rng&&)      = default;

    /**
     *  Draws from `counter` on. Use it to continue a stream whose counter was stored, or on the host to scramble a
     *  user's seed into a seed offset: Rng(userSeed).nextUInt64().
     */
    ALPAKA_FN_ACC explicit Rng(const RngCtr counter) noexcept : counter(counter) {}

    /**
     *  The Rng of the ray with index `rayPathIndex`, out of `numRaysTotal` rays in the whole trace. The counter range is
     *  split evenly among the rays, so each ray gets its own stretch of numbers, and `seedOffset` shifts all of them;
     *  the addition wraps modulo 2^64, which is intended.
     *
     *  `rayPathIndex` must be unique across all sources and batches, and `numRaysTotal` the same for every ray of the
     *  trace: then a ray's numbers do not depend on how the trace is split into batches.
     *
     *  Pass a scrambled seed as `seedOffset`, Rng(userSeed).nextUInt64(), not the user's seed itself: as a plain
     *  offset, seeds 42 and 43 would give the same numbers shifted by one step.
     *
     *  Preconditions: 0 <= rayPathIndex < numRaysTotal.
     */
    ALPAKA_FN_ACC explicit Rng(const int rayPathIndex, const int numRaysTotal, const RngCtr seedOffset) noexcept {
        const RngCtr MAX_UINT64 = ~(static_cast<RngCtr>(0));
        RngCtr workerCounterNum = MAX_UINT64 / static_cast<RngCtr>(numRaysTotal);
        counter                 = static_cast<RngCtr>(rayPathIndex) * workerCounterNum + seedOffset;
    }

    /**
     *  Integers. Without arguments, uniform over every value of the type. With arguments, uniform over [min, max],
     *  both ends included: nextInt32(0, 9) gives one of 0, 1, ..., 9.
     *
     *  Preconditions: min <= max.
     */
    ALPAKA_FN_ACC int32_t nextInt32();
    ALPAKA_FN_ACC int32_t nextInt32(int32_t min, int32_t max);
    ALPAKA_FN_ACC uint32_t nextUInt32();
    ALPAKA_FN_ACC uint32_t nextUInt32(uint32_t min, uint32_t max);
    ALPAKA_FN_ACC int64_t nextInt64();
    ALPAKA_FN_ACC int64_t nextInt64(int64_t min, int64_t max);
    ALPAKA_FN_ACC uint64_t nextUInt64();
    ALPAKA_FN_ACC uint64_t nextUInt64(uint64_t min, uint64_t max);

    /**
     *  Uniform floating point. Without arguments, in [0, 1): an evenly spaced grid of 2^24 (float) or 2^53 (double)
     *  steps, which includes 0 and never reaches 1. With arguments, that scaled onto [min, max), which very rarely
     *  rounds to exactly max (see the file doc); min == max gives min.
     *
     *  Preconditions: min <= max, both finite.
     */
    ALPAKA_FN_ACC float nextFloat();
    ALPAKA_FN_ACC float nextFloat(float min, float max);
    ALPAKA_FN_ACC double nextDouble();
    ALPAKA_FN_ACC double nextDouble(double min, double max);

    /**
     *  Normally distributed with `mean` and `stddev`, unbounded. A stddev of 0 gives the mean.
     *
     *  Preconditions: stddev >= 0, mean and stddev finite.
     */
    ALPAKA_FN_ACC float nextFloatNormal(float mean, float stddev);
    ALPAKA_FN_ACC double nextDoubleNormal(double mean, double stddev);

    /**
     *  Normally distributed with `mean` and `stddev`, truncated to [min, max], both ends included. Truncated means the
     *  bell curve with everything outside the window cut off and the rest rescaled; values outside are not moved onto
     *  the bounds.
     *
     *  The window need not be symmetric around the mean, and either bound may be infinite, e.g. [mean, inf) for the
     *  upper half. Every window costs about two tries at most on average, however narrow it is. A stddev of 0 gives the
     *  mean.
     *
     *  Preconditions: min <= mean <= max, stddev >= 0, mean and stddev finite. A window that does not hold the mean,
     *  i.e. one lying in a tail of the distribution, is not supported.
     */
    ALPAKA_FN_ACC float nextFloatNormal(float mean, float stddev, float min, float max);
    ALPAKA_FN_ACC double nextDoubleNormal(double mean, double stddev, double min, double max);

    /// where the next draw comes from. Public so that a ray can store it and continue its stream after it is loaded.
    RngCtr counter;
};

}  // namespace rayx::detail
