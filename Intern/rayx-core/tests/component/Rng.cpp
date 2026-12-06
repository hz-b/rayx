#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <limits>
#include <vector>

#include "rayx/Tracer/Kernel/Rng.h"
#include "support/Backends.h"
#include "support/DeviceRun.h"
#include "support/Statistics.h"

using rayx::detail::Rng;
using namespace rayx::test;

namespace {

constexpr double SQRT_2PI = 2.5066282746310002;

double normalPdf(const double x) { return std::exp(-0.5 * x * x) / SQRT_2PI; }
double normalCdf(const double x) { return 0.5 * std::erfc(-x / std::sqrt(2.0)); }
double xPdf(const double x) { return std::isinf(x) ? 0.0 : x * normalPdf(x); }

/// mean and standard deviation of a normal truncated to [lo, hi]
void truncatedMoments(const double mu, const double sigma, const double lo, const double hi, double& mean, double& sd) {
    const double a = (lo - mu) / sigma, b = (hi - mu) / sigma, z = normalCdf(b) - normalCdf(a);
    const double t = (normalPdf(a) - normalPdf(b)) / z;
    mean           = mu + sigma * t;
    sd             = sigma * std::sqrt(1 + (xPdf(a) - xPdf(b)) / z - t * t);
}

/// chi-square of observed counts against equal expected counts
double chiSquare(const std::vector<long>& counts, const long total) {
    const double expected = static_cast<double>(total) / static_cast<double>(counts.size());
    double chi2           = 0;
    for (const auto c : counts) chi2 += (c - expected) * (c - expected) / expected;
    return chi2;
}

}  // namespace

// ---- integers ----

TEST(Component_Rng, IntegerRangeIsUniform) {
    Rng rng(rayx::RngCtr(11));
    const long n = 700000;
    std::vector<long> counts(7);
    for (long i = 0; i < n; ++i) {
        const auto v = rng.nextInt32(-3, 3);
        ASSERT_GE(v, -3);
        ASSERT_LE(v, 3);
        ++counts[v + 3];
    }
    // 6 degrees of freedom: the 99.99 % quantile is 27.9
    EXPECT_LT(chiSquare(counts, n), 27.9);
}

TEST(Component_Rng, Unsigned64RangeIsUniform) {
    Rng rng(rayx::RngCtr(12));
    const long n = 300000;
    std::vector<long> counts(3);
    for (long i = 0; i < n; ++i) ++counts[rng.nextUInt64(10, 12) - 10];
    // 2 degrees of freedom: the 99.99 % quantile is 18.4
    EXPECT_LT(chiSquare(counts, n), 18.4);
}

TEST(Component_Rng, IntegerRangeEdges) {
    Rng rng(rayx::RngCtr(13));
    bool sawMin = false, sawMax = false;
    for (int i = 0; i < 10000; ++i) {
        const auto v = rng.nextUInt32(0, 1);
        sawMin |= v == 0;
        sawMax |= v == 1;
    }
    EXPECT_TRUE(sawMin && sawMax) << "both ends of an inclusive range must be reachable";

    EXPECT_EQ(rng.nextInt32(5, 5), 5);
    EXPECT_EQ(rng.nextInt64(-7, -7), -7);

    // the whole range of a type is a valid range, and must not overflow the span
    constexpr auto lo = std::numeric_limits<int64_t>::min(), hi = std::numeric_limits<int64_t>::max();
    bool sawNegative = false, sawPositive = false;
    for (int i = 0; i < 1000; ++i) {
        const auto v = rng.nextInt64(lo, hi);
        sawNegative |= v < 0;
        sawPositive |= v > 0;
    }
    EXPECT_TRUE(sawNegative && sawPositive);
}

// ---- uniform floating point ----

TEST(Component_Rng, UnitIntervalIsHalfOpenAndUniform) {
    Rng rng(rayx::RngCtr(14));
    Moments m;
    double lo = 1, hi = 0;
    const int n = 1000000;
    for (int i = 0; i < n; ++i) {
        const double v = rng.nextDouble();
        lo             = std::min(lo, v);
        hi             = std::max(hi, v);
        m.add(v);
    }
    EXPECT_GE(lo, 0.0);
    EXPECT_LT(hi, 1.0);
    const double sd = 1 / std::sqrt(12.0);
    EXPECT_NEAR(m.mean, 0.5, K_SIGMA * standardError(sd, m.n));
    EXPECT_NEAR(m.sd(), sd, K_SIGMA * standardErrorOfSd(sd, m.n, -1.2));
}

TEST(Component_Rng, RangeOfEqualBoundsGivesTheBound) {
    Rng rng(rayx::RngCtr(15));
    EXPECT_EQ(rng.nextDouble(2.5, 2.5), 2.5);
    EXPECT_EQ(rng.nextFloat(-1.0f, -1.0f), -1.0f);
}

// ---- normals ----

TEST(Component_Rng, NormalMoments) {
    Rng rng(rayx::RngCtr(16));
    Moments m;
    for (int i = 0; i < 1000000; ++i) {
        const double v = rng.nextDoubleNormal(2.0, 3.0);
        ASSERT_TRUE(std::isfinite(v));
        m.add(v);
    }
    EXPECT_NEAR(m.mean, 2.0, K_SIGMA * standardError(3.0, m.n));
    EXPECT_NEAR(m.sd(), 3.0, K_SIGMA * standardErrorOfSd(3.0, m.n));
}

TEST(Component_Rng, ZeroStddevGivesTheMean) {
    Rng rng(rayx::RngCtr(17));
    EXPECT_EQ(rng.nextDoubleNormal(1.5, 0.0), 1.5);
    EXPECT_EQ(rng.nextDoubleNormal(1.5, 0.0, 0.0, 3.0), 1.5);
    EXPECT_EQ(rng.nextDoubleNormal(1.0, 1.0, 1.0, 1.0), 1.0) << "a window of width zero holds only the mean";
}

struct TruncatedWindow {
    const char* name;
    double mean, sd, lo, hi;
};

class Component_RngTruncatedNormal : public testing::TestWithParam<TruncatedWindow> {};

// mean and standard deviation against the closed form of the truncated normal, and every draw inside the window
TEST_P(Component_RngTruncatedNormal, MomentsAndWindow) {
    const auto w = GetParam();
    Rng rng(rayx::RngCtr(18));
    Moments m;
    for (int i = 0; i < 500000; ++i) {
        const double v = rng.nextDoubleNormal(w.mean, w.sd, w.lo, w.hi);
        ASSERT_GE(v, w.lo);
        ASSERT_LE(v, w.hi);
        m.add(v);
    }
    double mean, sd;
    truncatedMoments(w.mean, w.sd, w.lo, w.hi, mean, sd);
    EXPECT_NEAR(m.mean, mean, K_SIGMA * standardError(sd, m.n));
    EXPECT_NEAR(m.sd(), sd, 0.01 * sd);
}

// windows on both sides of the switch between the two proposals, at sqrt(2 pi) standard deviations
INSTANTIATE_TEST_SUITE_P(, Component_RngTruncatedNormal,
                         testing::Values(TruncatedWindow{"SymmetricNarrow", 0, 1, -1, 1}, TruncatedWindow{"AsymmetricWide", 0, 1, -0.5, 3},
                                         TruncatedWindow{"OneSidedBelowSwitch", 0, 1, 0, 2.4},
                                         TruncatedWindow{"OneSidedAboveSwitch", 0, 1, 0, 2.6},
                                         TruncatedWindow{"LowerHalf", 0, 1, -INFINITY, 0}, TruncatedWindow{"Tiny", 0, 1, -0.01, 0.02},
                                         TruncatedWindow{"Scaled", 10, 0.2, 9.9, 10.3}),
                         [](const auto& info) { return std::string(info.param.name); });

// ---- the device draws the same numbers ----

namespace {

/// the first draws of the rng at counter i * 1000: integers, a uniform double and a normal
struct Draws {
    uint64_t u64;
    int32_t i32;
    double uniform;
    double normal;
};

struct DrawAt {
    ALPAKA_FN_ACC Draws operator()(const int i) const {
        Rng rng(rayx::RngCtr(i) * 1000);
        Draws d;
        d.u64     = rng.nextUInt64();
        d.i32     = rng.nextInt32(-1000, 1000);
        d.uniform = rng.nextDouble();
        d.normal  = rng.nextDoubleNormal(0.0, 1.0);
        return d;
    }
};

}  // namespace

class Component_RngOnDevice : public testing::TestWithParam<rayx::DeviceType> {};

// integers and uniform doubles are bit identical on every backend; normals go through log and cos, and agree to
// about machine precision
TEST_P(Component_RngOnDevice, MatchesHost) {
    const int n      = 1000;
    const auto onDev = runOnDevice<Draws>(GetParam(), DrawAt{}, n);
    for (int i = 0; i < n; ++i) {
        const auto host = DrawAt{}(i);
        ASSERT_EQ(onDev[i].u64, host.u64) << "at " << i;
        ASSERT_EQ(onDev[i].i32, host.i32) << "at " << i;
        ASSERT_EQ(onDev[i].uniform, host.uniform) << "at " << i;
        ASSERT_NEAR(onDev[i].normal, host.normal, 1e-14 * std::max(1.0, std::abs(host.normal))) << "at " << i;
    }
}

INSTANTIATE_TEST_SUITE_P(, Component_RngOnDevice, testing::ValuesIn(backends()), backendName);
