#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include "analytic/Optics.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::analytic;

namespace {

constexpr double DEG = PI / 180;

/**
 *  rays from the origin down onto a bare horizontal mirror of `substrate` 1 mm below, one per combination of grazing
 *  angle and energy; with the mirror horizontal, a ray emitted at psi meets it at grazing angle psi
 */
Rays traceBareMirror(const Material& substrate, const std::vector<double>& grazing, const std::vector<double>& energies,
                     const LocalElectricField polarization, const DeviceType device) {
    const auto source = productSource({0.0}, grazing, energies, polarization);
    const auto mirror = surface(horizontalAt({0, -1, 0}), MirrorBehavior{substrate, {}});
    return trace(Beamline{{source, mirror}}, device);
}

struct MaterialCase {
    const char* name;
    Material material;
    friend void PrintTo(const MaterialCase& c, std::ostream* os) { *os << c.name; }
};

}  // namespace

class Analytic_Reflectivity : public testing::TestWithParam<std::tuple<DeviceType, MaterialCase>> {};

/**
 *  A bare mirror reflects with the Fresnel amplitudes of a sharp vacuum/substrate interface. At grazing angle theta,
 *  with w = sqrt(n^2 - cos^2 theta) and n + ik from the material database:
 *      r_s = (sin theta - w) / (sin theta + w),   r_p = (n^2 sin theta - w) / (n^2 sin theta + w).
 *  The plane of incidence is vertical here, so horizontal polarization at the source (the field's first component) is
 *  s and vertical polarization is p. A unit field must come back with |E|^2 = |r_s|^2 resp. |r_p|^2, and s must stay
 *  pure s (no field in the plane of incidence), since s and p are the eigenmodes of an isotropic interface.
 *
 *  Grazing angles from 0.2 to 30 deg and energies from 100 eV to 8 keV, both sides of the critical angles, each energy
 *  a tabulated one, so the expectation does not depend on interpolation. Both sides compute the same closed form in
 *  double precision from the same table, so the tolerance is 1e-6 relative (plus 1e-12 absolute for the tiny
 *  reflectivities at large angles).
 */
TEST_P(Analytic_Reflectivity, BareMirrorFollowsFresnel) {
    const auto [device, materialCase] = GetParam();
    const auto table                  = refractiveIndices(materialCase.material);

    std::vector<double> energies;
    for (const double e : {100.0, 300.0, 1000.0, 3000.0, 8000.0}) energies.push_back(nearestTabulatedEnergy(table, e));
    const std::vector<double> grazing = {0.2 * DEG, 0.5 * DEG, 1 * DEG, 2 * DEG, 4 * DEG, 8 * DEG, 15 * DEG, 30 * DEG};

    for (const bool sPolarized : {true, false}) {
        const auto rays = traceBareMirror(materialCase.material, grazing, energies, sPolarized ? horizontalPolarization() : verticalPolarization(), device);
        const auto emitted = emissionEventByPath(rays);
        const auto hits    = eventsAt(rays, 1);
        ASSERT_EQ(hits.size(), grazing.size() * energies.size()) << "every ray reaches the mirror";

        for (const int i : hits) {
            const int e          = emitted.at(rays.pathId[i]);
            const double theta   = psiOf(direction(rays, e));
            const double energy  = rays.energy[i];
            const cplx n         = refractiveIndexAt(table, energy);
            const double want    = std::norm(sPolarized ? fresnelRs(n, theta) : fresnelRp(n, theta));
            const auto E         = field(rays, i);
            const double got     = intensity(E);
            const std::string at = std::string(sPolarized ? "s" : "p") + " at " + std::to_string(theta / DEG) + " deg, " +
                                   std::to_string(energy) + " eV";
            EXPECT_NEAR(direction(rays, i).y, std::sin(theta), 1e-12) << at << ": law of reflection";
            EXPECT_NEAR(got, want, 1e-6 * want + 1e-12) << at << ", n = " << n;
            if (sPolarized) {
                EXPECT_LT(std::norm(E[1]) + std::norm(E[2]), 1e-12 * (got + 1e-300)) << at << ": s must stay s";
            }
        }
    }
}

class Analytic_TotalExternalReflection : public testing::TestWithParam<DeviceType> {};

/**
 *  Total external reflection, on silicon at 1 keV, below its K edge, where beta / delta is small and the expansions
 *  below hold. X-rays see n = 1 - delta + i beta < 1, and below the critical angle
 *  theta_c = sqrt(2 delta) the transmitted wave is evanescent. Three limits of the Fresnel equations for s polarization,
 *  with delta and beta from the table at a tabulated energy:
 *  - well below theta_c, at theta_c / 2: w = a + ib with b = sqrt(theta_c^2 - theta^2) and a = beta / b to first order,
 *    so 1 - R = 4 theta a / (theta^2 + b^2) = 1.15 beta / delta. R must exceed 1 - 2 beta / delta.
 *  - above theta_c the reflectivity collapses: at 2 theta_c the asymptote below gives 0.004 (25 % uncertain at this
 *    angle), so R must be below 0.01.
 *  - far above, theta = 10 theta_c: r_s -> (n^2 - 1) / (4 sin^2 theta), so R = (delta^2 + beta^2) / (4 sin^4 theta),
 *    with relative corrections of order (theta_c / theta)^2 = 1 %. R must agree to 5 %.
 */
TEST_P(Analytic_TotalExternalReflection, SiliconBelowAndAboveTheCriticalAngle) {
    const auto device   = GetParam();
    const auto silicon  = materials::bulk::Si;
    const auto table    = refractiveIndices(silicon);
    const double energy               = nearestTabulatedEnergy(table, 1000.0);
    const cplx n                      = refractiveIndexAt(table, energy);
    const double delta = 1 - n.real(), beta = n.imag();
    const double thetaC = std::sqrt(2 * delta);

    const std::vector<double> grazing = {thetaC / 2, 2 * thetaC, 10 * thetaC};
    const auto rays                   = traceBareMirror(silicon, grazing, {energy}, horizontalPolarization(), device);
    const auto emitted                = emissionEventByPath(rays);
    const auto hits                   = eventsAt(rays, 1);
    ASSERT_EQ(hits.size(), grazing.size());

    for (const int i : hits) {
        const double theta = psiOf(direction(rays, emitted.at(rays.pathId[i])));
        const double R     = intensity(field(rays, i));
        if (theta < thetaC) {
            EXPECT_GT(R, 1 - 2 * beta / delta) << "below the critical angle " << thetaC << " rad";
        } else if (theta < 5 * thetaC) {
            EXPECT_LT(R, 0.01) << "at twice the critical angle " << thetaC << " rad";
        } else {
            const double s4 = std::pow(std::sin(theta), 4);
            EXPECT_NEAR(R, (delta * delta + beta * beta) / (4 * s4), 0.05 * (delta * delta + beta * beta) / (4 * s4)) << "far above the critical angle";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_TotalExternalReflection, testing::ValuesIn(backends()), backendName);

INSTANTIATE_TEST_SUITE_P(, Analytic_Reflectivity,
                         testing::Combine(testing::ValuesIn(backends()),
                                          testing::Values(MaterialCase{"Au", materials::bulk::Au}, MaterialCase{"Si", materials::bulk::Si})),
                         [](const auto& info) {
                             return backendName(testing::TestParamInfo<DeviceType>(std::get<0>(info.param), info.index)) +
                                    std::get<1>(info.param).name;
                         });
