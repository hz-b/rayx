#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <vector>

#include "analytic/Optics.h"
#include "support/Backends.h"
#include "support/Beamline.h"
#include "support/Statistics.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::analytic;

namespace {

/// the emission events of a trace of `source` alone
std::vector<int> emissions(const Rays& rays) {
    std::vector<int> result;
    for (int i = 0; i < rays.size(); ++i)
        if (rays.eventType[i] == EventType::Emitted) result.push_back(i);
    return result;
}

/// the integral of x^k f(x) over [a, b], f linear from fa to fb, in closed form
double segmentMoment(const double a, const double b, const double fa, const double fb, const int k) {
    const double c1 = (fb - fa) / (b - a), c0 = fa - c1 * a;
    return c0 * (std::pow(b, k + 1) - std::pow(a, k + 1)) / (k + 1) + c1 * (std::pow(b, k + 2) - std::pow(a, k + 2)) / (k + 2);
}

/// the modified Bessel function K_nu(z) = integral over t from 0 to infinity of exp(-z cosh t) cosh(nu t), z > 0
double besselK(const double nu, const double z) {
    constexpr double h = 0.02;
    double sum         = 0.5 * std::exp(-z);
    for (int i = 1; z * std::cosh(h * i) < 60.0; ++i) sum += std::exp(-z * std::cosh(h * i)) * std::cosh(nu * h * i);
    return h * sum;
}

/**
 *  the intensity of bending magnet radiation at vertical angle psi [rad], up to a factor that does not depend on psi
 *  (K.-J. Kim, X-Ray Data Booklet, section 2.1): with X = gamma psi, y = E / E_c and xi = y (1 + X^2)^(3/2) / 2
 *      (1 + X^2)^2 [K_{2/3}(xi)^2 + X^2 / (1 + X^2) K_{1/3}(xi)^2]
 */
double bendingMagnetIntensity(const double psi, const double gamma, const double y) {
    const double X2 = gamma * psi * gamma * psi;
    const double xi = 0.5 * y * std::pow(1.0 + X2, 1.5);
    const double k2 = besselK(2.0 / 3.0, xi), k1 = besselK(1.0 / 3.0, xi);
    return (1.0 + X2) * (1.0 + X2) * (k2 * k2 + X2 / (1.0 + X2) * k1 * k1);
}

constexpr double SQRT12 = 3.4641016151377544;

}  // namespace

class Analytic_SourceDistribution : public testing::TestWithParam<DeviceType> {};

/**
 *  A point source draws every attribute independently from its distribution. The emission events (in the source's
 *  frame) give them back: the origin as the position, the energy, and the angles from the direction
 *  (cos psi sin phi, -sin psi, cos psi cos phi), i.e. phi = atan2(dx, dz) and psi = asin(-dy).
 *
 *  UniformDistribution{center, width} is uniform on [center - width / 2, center + width / 2] (width taken as the full
 *  width): mean = center, sd = width / sqrt 12. GaussianDistribution{mean, sd} is normal: mean, sd, and 68.27 % of the
 *  draws within one sd. Every range must hold strictly, and both ends of a uniform range must be approached to within
 *  1e-3 of its width (the chance that 100000 draws all miss a 1e-3 sliver is e^-100). Moments and fractions are
 *  checked to K_SIGMA standard errors.
 */
TEST_P(Analytic_SourceDistribution, UniformAndGaussian) {
    const int n      = 100000;
    auto source      = pointSource(n);
    source.rayOrigin = {UniformDistribution{1.5, 4.0}, GaussianDistribution{-2.0, 0.5}, 0.0};
    source.rayAngle  = {GaussianDistribution{1e-3, 2e-3}, UniformDistribution{0.0, 4e-3}};
    source.rayEnergy = GaussianDistribution{1000.0, 10.0};

    const auto rays = trace(Beamline{{source}}, GetParam());
    const auto ids  = emissions(rays);
    ASSERT_EQ(ids.size(), static_cast<size_t>(n));

    Moments x, y, phi, psi, energy;
    double xLo = 1e300, xHi = -1e300, psiLo = 1e300, psiHi = -1e300;
    long withinOneSd = 0;
    for (const int i : ids) {
        const auto d = direction(rays, i);
        x.add(rays.positionX[i]);
        y.add(rays.positionY[i]);
        phi.add(phiOf(d));
        psi.add(psiOf(d));
        energy.add(rays.energy[i]);
        ASSERT_EQ(rays.positionZ[i], 0.0);
        xLo = std::min(xLo, rays.positionX[i]), xHi = std::max(xHi, rays.positionX[i]);
        psiLo = std::min(psiLo, psiOf(d)), psiHi = std::max(psiHi, psiOf(d));
        withinOneSd += std::abs(rays.positionY[i] + 2.0) < 0.5;
    }

    EXPECT_GE(xLo, -0.5);
    EXPECT_LE(xHi, 3.5);
    EXPECT_LT(xLo, -0.5 + 4e-3);
    EXPECT_GT(xHi, 3.5 - 4e-3);
    EXPECT_NEAR(x.mean, 1.5, K_SIGMA * standardError(4 / SQRT12, x.n));
    EXPECT_NEAR(x.sd(), 4 / SQRT12, K_SIGMA * standardErrorOfSd(4 / SQRT12, x.n, -1.2));

    EXPECT_GE(psiLo, -2e-3 - 1e-15);
    EXPECT_LE(psiHi, 2e-3 + 1e-15);
    EXPECT_NEAR(psi.mean, 0.0, K_SIGMA * standardError(4e-3 / SQRT12, psi.n));
    EXPECT_NEAR(psi.sd(), 4e-3 / SQRT12, K_SIGMA * standardErrorOfSd(4e-3 / SQRT12, psi.n, -1.2));

    EXPECT_NEAR(y.mean, -2.0, K_SIGMA * standardError(0.5, y.n));
    EXPECT_NEAR(y.sd(), 0.5, K_SIGMA * standardErrorOfSd(0.5, y.n));
    EXPECT_NEAR(static_cast<double>(withinOneSd) / n, 0.682689, K_SIGMA * standardErrorOfFraction(0.682689, n));

    EXPECT_NEAR(phi.mean, 1e-3, K_SIGMA * standardError(2e-3, phi.n));
    EXPECT_NEAR(phi.sd(), 2e-3, K_SIGMA * standardErrorOfSd(2e-3, phi.n));

    EXPECT_NEAR(energy.mean, 1000.0, K_SIGMA * standardError(10.0, energy.n));
    EXPECT_NEAR(energy.sd(), 10.0, K_SIGMA * standardErrorOfSd(10.0, energy.n));
}

/**
 *  ValuesDistribution draws each of its values with equal probability; WeightedValuesDistribution with smooth = false
 *  draws only its values, each with probability proportional to its weight (documented in model_api.h). Here energies
 *  {100, 200, 300} must come out 1/3 each and origins x in {-1, 0, 2} with weights {1, 2, 5} must come out 1/8, 2/8
 *  and 5/8, nothing else, to K_SIGMA standard errors of a fraction.
 */
TEST_P(Analytic_SourceDistribution, ValuesAndWeightedValues) {
    const int n      = 100000;
    auto source      = pointSource(n);
    source.rayEnergy = WeightedValuesDistribution{.values = {100.0, 200.0, 300.0}, .weights = std::nullopt};
    source.rayOrigin = {WeightedValuesDistribution{.values  = {-1.0, 0.0, 2.0},
                                                   .weights = WeightedValuesDistribution::Weighted{.weights = {1.0, 2.0, 5.0}, .smooth = false}},
                        0.0, 0.0};

    const auto rays = trace(Beamline{{source}}, GetParam());
    const auto ids  = emissions(rays);
    ASSERT_EQ(ids.size(), static_cast<size_t>(n));

    std::map<double, long> energies, xs;
    for (const int i : ids) ++energies[rays.energy[i]], ++xs[rays.positionX[i]];

    ASSERT_EQ(energies.size(), 3u) << "only the listed energies may be drawn";
    for (const double e : {100.0, 200.0, 300.0})
        EXPECT_NEAR(static_cast<double>(energies[e]) / n, 1.0 / 3, K_SIGMA * standardErrorOfFraction(1.0 / 3, n)) << e << " eV";

    ASSERT_EQ(xs.size(), 3u) << "only the listed values may be drawn when smooth is false";
    const std::map<double, double> want = {{-1.0, 1.0 / 8}, {0.0, 2.0 / 8}, {2.0, 5.0 / 8}};
    for (const auto& [value, p] : want)
        EXPECT_NEAR(static_cast<double>(xs[value]) / n, p, K_SIGMA * standardErrorOfFraction(p, n)) << "x = " << value;
}

/**
 *  WeightedValuesDistribution with smooth = true: the weights sample a density at the values, linear in between, and
 *  any value from the first to the last can be drawn (model_api.h). Values {0, 1, 3} with weights {0, 2, 1} give the
 *  density 2x on [0, 1] and 2 - (x - 1) / 2 on [1, 3], of total area 4. Its moments follow by integrating x^k over the
 *  two linear pieces: mean 19/12, sd 0.7312, and the excess kurtosis for the sd's standard error. The fraction below 1 is 1/4 and below 0.5 is 1/16.
 * All draws must lie in [0, 3]; moments and fractions to K_SIGMA standard errors.
 */
TEST_P(Analytic_SourceDistribution, SmoothWeightedValuesFollowTheLinearDensity) {
    const std::vector<double> values = {0.0, 1.0, 3.0}, weights = {0.0, 2.0, 1.0};
    const int n      = 100000;
    auto source      = pointSource(n);
    source.rayOrigin = {
        0.0, WeightedValuesDistribution{.values = values, .weights = WeightedValuesDistribution::Weighted{.weights = weights, .smooth = true}}, 0.0};

    double m[5] = {};
    for (size_t s = 0; s + 1 < values.size(); ++s)
        for (int k = 0; k < 5; ++k) m[k] += segmentMoment(values[s], values[s + 1], weights[s], weights[s + 1], k);
    for (int k = 4; k >= 0; --k) m[k] /= m[0];  // raw moments of the normalized density
    const double mean = m[1], var = m[2] - mean * mean, sd = std::sqrt(var);
    const double central4       = m[4] - 4 * mean * m[3] + 6 * mean * mean * m[2] - 3 * std::pow(mean, 4);
    const double excessKurtosis = central4 / (var * var) - 3;

    const auto rays = trace(Beamline{{source}}, GetParam());
    const auto ids  = emissions(rays);
    ASSERT_EQ(ids.size(), static_cast<size_t>(n));

    Moments y;
    long belowOne = 0, belowHalf = 0;
    for (const int i : ids) {
        const double v = rays.positionY[i];
        ASSERT_GE(v, 0.0);
        ASSERT_LE(v, 3.0);
        y.add(v);
        belowOne += v < 1.0;
        belowHalf += v < 0.5;
    }
    EXPECT_NEAR(y.mean, mean, K_SIGMA * standardError(sd, y.n));
    EXPECT_NEAR(y.sd(), sd, K_SIGMA * standardErrorOfSd(sd, y.n, excessKurtosis));
    EXPECT_NEAR(static_cast<double>(belowOne) / n, 0.25, K_SIGMA * standardErrorOfFraction(0.25, n));
    EXPECT_NEAR(static_cast<double>(belowHalf) / n, 1.0 / 16, K_SIGMA * standardErrorOfFraction(1.0 / 16, n));
}

INSTANTIATE_TEST_SUITE_P(, Analytic_SourceDistribution, testing::ValuesIn(backends()), backendName);

class Analytic_OriginShift : public testing::TestWithParam<DeviceType> {};

/**
 *  originShiftAlongDirection moves each ray's start along its own direction, after origin and direction are drawn
 *  (model_api.h): start = origin + s * direction. With the origin fixed at 0 and s = -500 mm, every emission position
 *  must be -500 mm along its direction, to the arithmetic (1e-9 mm on 500 mm).
 */
TEST_P(Analytic_OriginShift, StartMovesAlongTheDirection) {
    const double s                   = -500;
    auto source                      = pointSource(1000);
    source.rayAngle                  = {UniformDistribution{0.0, 0.02}, UniformDistribution{0.0, 0.02}};
    source.originShiftAlongDirection = s;

    const auto rays = trace(Beamline{{source}}, GetParam());
    const auto ids  = emissions(rays);
    ASSERT_EQ(ids.size(), 1000u);
    for (const int i : ids) EXPECT_LT(glm::length(position(rays, i) - s * direction(rays, i)), 1e-9);
}

/**
 *  The documented use of a negative shift: rays of different directions all pass through the origin, at the same
 *  optical path length, e.g. a sweep of incidence angles onto one spot of a mirror. A mirror with its centre at the
 *  source's origin, at grazing angle 0.05 rad, is hit by rays of +-10 mrad started 1000 mm before it: every hit must lie
 *  at the mirror's centre (local origin) and carry the same optical path length, both to 1e-9 mm, the arithmetic on
 *  1000 mm.
 */
TEST_P(Analytic_OriginShift, NegativeShiftConvergesOntoTheOrigin) {
    auto source                      = pointSource(1000);
    source.rayAngle                  = {UniformDistribution{0.0, 0.02}, UniformDistribution{0.0, 0.02}};
    source.originShiftAlongDirection = -1000;
    const auto mirror                = surface(mirrorAt({0, 0, 0}, 0.05), MirrorBehavior{materials::bulk::Au, {}});

    const auto rays = trace(Beamline{{source, mirror}}, GetParam());
    const auto hits = eventsAt(rays, 1);
    ASSERT_EQ(hits.size(), 1000u);
    const double opl = rays.opticalPathLength[hits.front()];
    for (const int i : hits) {
        EXPECT_LT(glm::length(position(rays, i)), 1e-9) << "hit away from the origin [mm]";
        EXPECT_NEAR(rays.opticalPathLength[i], opl, 1e-9) << "optical path length at the origin [mm]";
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_OriginShift, testing::ValuesIn(backends()), backendName);

//////////////////////////////////////////////////////////////
// dipole source
//////////////////////////////////////////////////////////////

namespace {

struct DipoleCase {
    double photonEnergy;  ///< [eV]
    double energySpread;  ///< [eV]
    double lo, hi;        ///< the angles of the rays with energies in [lo, hi] are checked [eV]
};

}  // namespace

class Analytic_DipoleSource : public testing::TestWithParam<DeviceType> {};

/**
 *  A dipole emits its photons of energy E with vertical angles distributed as the bending magnet radiation's intensity
 *  at E (bendingMagnetIntensity above), here without an electron beam divergence. The source cuts the angles off far
 *  out in the tails, where exactly is not specified, so the check is conditional on |psi| < psiMax, the angle beyond which the
 *  intensity stays below a tenth of its largest value: the fractions of the rays in six equal bins of |psi| / psiMax
 *  must match the integral of the intensity over them, and as many rays must go up as down.
 *
 *  The cases: 500 eV, below the critical energy of 2.5 keV; 10 eV, where the intensity is largest off axis; and a band
 *  of 400 .. 1600 eV, checked at its upper end, whose intensity exceeds that at the band's centre. For the band, the
 *  intensity is taken at the mean energy of the checked slice, which is narrow enough for that.
 */
TEST_P(Analytic_DipoleSource, VerticalAnglesFollowTheSynchrotronRadiation) {
    constexpr double electronEnergy = 1.7;    // [GeV]
    constexpr double criticalEnergy = 2.505;  // [keV]
    const double gamma              = electronEnergy / 0.51099895e-3;

    for (const auto& c : {DipoleCase{500.0, 0.0, 499.0, 501.0}, DipoleCase{10.0, 0.0, 9.0, 11.0}, DipoleCase{1000.0, 1200.0, 1500.0, 1600.0}}) {
        SCOPED_TRACE(testing::Message() << c.photonEnergy << " eV, spread " << c.energySpread << " eV");

        const auto source = DipoleSource{.globalTransform                = glm::dmat4(1.0),
                                         .numRays                        = 400000,
                                         .bendingRadius                  = 4.35,
                                         .electronEnergyOrientation      = ElectronEnergyOrientation::Clockwise,
                                         .width                          = 0.0,
                                         .height                         = 0.0,
                                         .electronEnergy                 = electronEnergy,
                                         .criticalEnergy                 = criticalEnergy,
                                         .photonEnergy                   = c.photonEnergy,
                                         .verticalElectronBeamDivergence = 0.0,
                                         .energySpread                   = c.energySpread,
                                         .horizontalDivergence           = 1e-3};
        const auto rays   = trace(Beamline{{source}}, GetParam());

        std::vector<double> angles;
        Moments energy;
        for (const int i : emissions(rays)) {
            if (rays.energy[i] < c.lo || rays.energy[i] > c.hi) continue;
            angles.push_back(psiOf(direction(rays, i)));
            energy.add(rays.energy[i]);
        }
        ASSERT_GT(angles.size(), 10000u);

        const double y = energy.mean / (criticalEnergy * 1000.0);
        const auto f   = [&](const double psi) { return bendingMagnetIntensity(psi, gamma, y); };

        double largest = 0.0, psiMax = 0.0;
        for (double psi = 0.0; psi < 50.0 / gamma; psi += 0.01 / gamma) largest = std::max(largest, f(psi));
        for (double psi = 0.0; psi < 50.0 / gamma; psi += 0.01 / gamma)
            if (f(psi) > largest / 10) psiMax = psi;

        constexpr int bins = 6, steps = 100;
        std::vector<double> expected(bins, 0.0);
        double total = 0.0;
        for (int k = 0; k < bins; ++k) {
            for (int j = 0; j < steps; ++j) expected[k] += f((k + (j + 0.5) / steps) * psiMax / bins);
            total += expected[k];
        }

        std::vector<int> observed(bins, 0);
        int inside = 0, up = 0;
        for (const double psi : angles) {
            if (std::abs(psi) >= psiMax) continue;
            ++observed[std::min(static_cast<int>(std::abs(psi) / psiMax * bins), bins - 1)];
            ++inside;
            up += psi > 0;
        }

        EXPECT_NEAR(static_cast<double>(up) / inside, 0.5, K_SIGMA * standardErrorOfFraction(0.5, inside)) << "rays going up";
        for (int k = 0; k < bins; ++k) {
            const double p = expected[k] / total;
            EXPECT_NEAR(static_cast<double>(observed[k]) / inside, p, K_SIGMA * standardErrorOfFraction(p, inside))
                << "bin " << k << " of |psi| < " << psiMax * 1000 << " mrad";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_DipoleSource, testing::ValuesIn(backends()), backendName);
