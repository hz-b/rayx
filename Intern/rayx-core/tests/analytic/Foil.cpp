#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "analytic/Optics.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::analytic;

namespace {

struct FoilCase {
    const char* name;
    Material material;
    double energy;  ///< eV, rounded to the nearest tabulated one
    friend void PrintTo(const FoilCase& c, std::ostream* os) { *os << c.name; }
};

}  // namespace

class Analytic_Foil : public testing::TestWithParam<std::tuple<DeviceType, FoilCase>> {};

/**
 *  Beer-Lambert through a free standing foil: inside a medium of index n + ik the wave decays with the imaginary part
 *  of its normal wave number, so a slab of thickness d at grazing angle theta transmits
 *      T = exp(-2 k0 d Im w),   w = sqrt(n^2 - cos^2 theta),   k0 = 2 pi / lambda,
 *  which at normal incidence (w = n) is exp(-4 pi k d / lambda). The thickness is chosen so that T = 1/e at normal
 *  incidence (d of a few um), and the foil is also tilted to 45 deg, where the path is longer by about sqrt 2.
 *
 *  The interfaces reflect |r|^2 ~ (delta / (2 sin^2 theta))^2 < 1e-6 at these angles, and multiple reflections
 *  inside the slab are smaller still, so T must hold to 1e-4 relative. A parallel slab between vacuum on both sides
 *  does not change the direction of a ray, which must hold to the arithmetic.
 *
 *  The foil's thickness is given in nm, as model_api.h documents for thicknesses and roughnesses.
 */
TEST_P(Analytic_Foil, TransmissionFollowsBeerLambert) {
    const auto [device, foilCase] = GetParam();
    const auto table              = refractiveIndices(foilCase.material);
    const double energy           = nearestTabulatedEnergy(table, foilCase.energy);
    const cplx n                  = refractiveIndexAt(table, energy);
    const double k0               = 2 * PI / wavelength(energy);
    const double d                = 1 / (2 * k0 * n.imag());  // exp(-2 k0 d k) = 1/e at normal incidence

    for (const double theta : {PI / 2, PI / 4}) {
        auto source = pointSource(10, energy);
        const auto foil =
            surface(mirrorAt({0, 0, 100}, theta), FoilBehavior{.substrate = foilCase.material, .substrateThickness = d * 1e6 /* mm -> nm */, .substrateRoughness = 0.0, .coating = {}});
        const auto screen = detector(screenAt({0, 0, 200}));

        const auto rays = trace(Beamline{{source, foil, screen}}, device);
        const auto hits = eventsAt(rays, 2);
        ASSERT_EQ(hits.size(), 10u) << "at " << theta << " rad";

        // every ray is the same here, so the first one stands for all
        const double want = std::exp(-2 * k0 * d * normalWaveNumber(n, theta).imag());
        EXPECT_NEAR(intensity(field(rays, hits.front())), want, 1e-4 * want) << "grazing " << theta << " rad, " << energy << " eV, d = " << d << " mm";
        for (const int i : hits) {
            const auto dir = direction(rays, i);
            EXPECT_NEAR(dir.x, 0.0, 1e-12);
            EXPECT_NEAR(dir.y, -1.0, 1e-12) << "a parallel slab must not deflect the ray";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_Foil,
                         testing::Combine(testing::ValuesIn(backends()),
                                          testing::Values(FoilCase{"Al1000eV", materials::bulk::Al, 1000.0}, FoilCase{"Be500eV", materials::bulk::Be, 500.0})),
                         [](const auto& info) {
                             return backendName(testing::TestParamInfo<DeviceType>(std::get<0>(info.param), info.index)) +
                                    std::get<1>(info.param).name;
                         });
