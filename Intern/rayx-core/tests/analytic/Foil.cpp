#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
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

constexpr double DEG = PI / 180;
constexpr double EPS = std::numeric_limits<double>::epsilon();

/**
 *  A foil at one energy, for the reference: vacuum | layers | substrate | vacuum. Media j = 0 (vacuum), 1..M (the
 *  M = N + 1 finite media: the N layers, then the substrate), M + 1 (vacuum). `material` of a finite medium is an index
 *  into `indices`, so that media of the same material share the same interpolation error.
 */
struct FoilStack {
    std::vector<IndexAt> indices;
    std::vector<size_t> material;   ///< per finite medium, into indices
    std::vector<double> thickness;  ///< per finite medium, mm
};

struct LayerSpec {
    Material material;
    double thicknessNm;
};

/// the reference stack of a foil of `substrate` (thickness in nm) under `layers`
FoilStack foilStackAt(const std::vector<LayerSpec>& layers, const Material& substrate, const double thicknessNm, const double energy) {
    FoilStack stack;
    std::vector<Material> distinct;
    const auto indexOf = [&](const Material& m) {
        for (size_t k = 0; k < distinct.size(); ++k)
            if (distinct[k].formula == m.formula && distinct[k].density == m.density) return k;
        distinct.push_back(m);
        stack.indices.push_back(indexAt(m, energy));
        return distinct.size() - 1;
    };
    for (const auto& l : layers) {
        stack.material.push_back(indexOf(l.material));
        stack.thickness.push_back(l.thicknessNm * 1e-6);  // nm -> mm
    }
    stack.material.push_back(indexOf(substrate));
    stack.thickness.push_back(thicknessNm * 1e-6);
    return stack;
}

Coating coatingOf(const std::vector<LayerSpec>& layers) {
    Coating coating;
    for (const auto& l : layers) coating.push_back(CoatingLayer{.material = l.material, .thickness = l.thicknessNm});
    return coating;
}

struct AiryResult {
    cplx ts, tp;
    double roundoff;  ///< bound on the round-off error of either amplitude
};

/**
 *  The transmission amplitude of a stack between vacuum on both sides, textbook Airy recursion: with w_j =
 *  sqrt(n_j^2 - cos^2 theta) on the decaying branch (w_0 = w_M+1 = sin theta), q_j = w_j (s) or w_j / n_j^2 (p), and
 *  the interface j / j+1
 *      r_j,j+1 = (q_j - q_j+1) / (q_j + q_j+1),   t_j,j+1 = 2 q_j / (q_j + q_j+1),
 *  from the exit side up R_M = r_M,M+1, T_M = t_M,M+1, and for j = M..1, phi_j = exp(i k0 w_j d_j),
 *      T_j-1 = t_j-1,j T_j phi_j / (1 + r_j-1,j R_j phi_j^2),   R_j-1 = (r_j-1,j + R_j phi_j^2) / (1 + r_j-1,j R_j phi_j^2),
 *  and T_0 is the stack's amplitude transmission. For p, t above is the transmission of the tangential magnetic field;
 *  the electric field's differs by n_j / n_j+1 per interface, a product that telescopes to n_0 / n_M+1 = 1 between
 *  vacuum and vacuum, so T_0 is the electric field's amplitude as well. With the same medium on both sides at the same
 *  angle, the transmitted intensity is |T_0|^2.
 *
 *  Round-off, as for the Parratt reference of Coating.cpp: w_j carries a relative error of 2 eps / |w_j|^2 from the
 *  cancellation in n^2 - cos^2 theta, every interface coefficient a few tens of operations (32 eps each) on top, and
 *  each recursion step divides by |1 + r R phi^2|. With M + 1 interfaces:
 *      (M + 1) 32 eps / min |w_j|^2 / min |1 + r R phi^2|,
 *  which is `roundoff`, absolute on T_0 (|T_0| <= 1: a passive stack transmits at most what arrives).
 */
AiryResult airy(const std::vector<cplx>& n, const std::vector<double>& thickness, const double theta, const double energy) {
    const double k0 = 2 * PI / wavelength(energy);
    const size_t M  = thickness.size();
    std::vector<cplx> w(M + 2), n2(M + 2);
    w[0] = w[M + 1] = std::sin(theta);
    n2[0] = n2[M + 1] = 1;
    double minW2      = std::norm(w[0]);
    for (size_t j = 1; j <= M; ++j) {
        w[j]  = normalWaveNumber(n[j - 1], theta);
        n2[j] = n[j - 1] * n[j - 1];
        minW2 = std::min(minW2, std::norm(w[j]));
    }
    double minDen  = 1;
    const auto run = [&](const bool p) {
        const auto q = [&](const size_t j) { return p ? w[j] / n2[j] : w[j]; };
        const auto r = [&](const size_t j) { return (q(j) - q(j + 1)) / (q(j) + q(j + 1)); };
        const auto t = [&](const size_t j) { return 2.0 * q(j) / (q(j) + q(j + 1)); };
        cplx R = r(M), T = t(M);
        for (size_t j = M; j >= 1; --j) {
            const cplx phi = std::exp(cplx(0, k0 * thickness[j - 1]) * w[j]);
            const cplx den = 1.0 + r(j - 1) * R * phi * phi;
            minDen         = std::min(minDen, std::abs(den));
            T              = t(j - 1) * T * phi / den;
            R              = (r(j - 1) + R * phi * phi) / den;
        }
        return T;
    };
    AiryResult result{run(false), run(true), 0};
    result.roundoff = static_cast<double>(M + 1) * 32 * EPS / minW2 / minDen;
    return result;
}

std::vector<cplx> indicesOf(const FoilStack& stack, const int perturbed = -1, const cplx delta = 0) {
    std::vector<cplx> n;
    for (const auto m : stack.material) n.push_back(stack.indices[m].n + (static_cast<int>(m) == perturbed ? delta : 0));
    return n;
}

/**
 *  The transmitted intensity the reference predicts for one polarization, and how far a correct tracer may lie from
 *  it, built as expectReflectivity of Coating.cpp:
 *  - round-off: 2 |T_0| roundoff + roundoff^2;
 *  - interpolation: every material's n moved by its spread (`indexAt`), real and imaginary part separately, the
 *    changes of |T_0|^2 added up in magnitude;
 *  - 1e-6 T, the margin for two double precision evaluations of the same closed form in different algebra (the
 *    Beer-Lambert test grants 1e-4 for its approximation; this one has none).
 */
struct Expectation {
    double T;
    double tolerance;
    cplx t;  ///< the nominal amplitude
};

Expectation expectTransmission(const FoilStack& stack, const double theta, const double energy, const bool sPolarized) {
    const auto amplitude = [&](const AiryResult& res) { return sPolarized ? res.ts : res.tp; };
    const auto nominal   = airy(indicesOf(stack), stack.thickness, theta, energy);
    const cplx t         = amplitude(nominal);
    const double want    = std::norm(t);
    double tol           = 2 * std::abs(t) * nominal.roundoff + nominal.roundoff * nominal.roundoff + 1e-6 * want;
    for (size_t m = 0; m < stack.indices.size(); ++m) {
        const auto& idx  = stack.indices[m];
        const auto moved = [&](const cplx delta) {
            return std::norm(amplitude(airy(indicesOf(stack, static_cast<int>(m), delta), stack.thickness, theta, energy)));
        };
        if (idx.spreadRe > 0) tol += std::abs(moved(cplx(idx.spreadRe, 0)) - want);
        if (idx.spreadIm > 0) tol += std::abs(moved(cplx(0, idx.spreadIm)) - want);
    }
    return {want, tol, t};
}

/**
 *  one ray straight along z through a foil at z = 100 mm, tilted to grazing angle `theta` (rotation about x, so the
 *  plane of incidence is vertical: horizontal polarization is s, vertical is p), onto a detector at z = 200 mm. With
 *  `fromBehind` the foil is turned by 180 deg about its local z (local x and y reversed), so the ray meets the same
 *  plane at the same angle but on the face opposite to the one it meets otherwise. Returns the field at the detector,
 *  or nothing if the ray does not get there.
 */
std::optional<ElectricField> transmitted(const FoilBehavior& foil, const double theta, const double energy, const bool sPolarized,
                                         const bool fromBehind, const DeviceType device) {
    auto transform = mirrorAt({0, 0, 100}, theta);
    if (fromBehind) transform[0] = -transform[0], transform[1] = -transform[1];
    auto source         = pointSource(1, energy);
    source.polarization = sPolarized ? horizontalPolarization() : verticalPolarization();
    const auto rays     = trace(Beamline{{source, surface(transform, foil), detector(screenAt({0, 0, 200}))}}, device);
    const auto hits     = eventsAt(rays, 2);
    if (hits.size() != 1) return std::nullopt;
    return field(rays, hits.front());
}

/// the coated foil of the tests below: 10 nm B4C (layer 0) over 3 nm W, on 100 nm silicon
const Material FOIL_SUBSTRATE   = materials::bulk::Si;
constexpr double FOIL_THICKNESS = 100.0;  // nm
std::vector<LayerSpec> foilCoating() { return {{materials::thin::BoronCarbide, 10.0}, {materials::thin::W, 3.0}}; }

/// grazing angles from below the critical angle of W at 8 keV (about 0.5 deg) to normal incidence
const std::vector<double> FOIL_GRAZING = {0.3 * DEG, 0.4 * DEG, 0.5 * DEG, 0.7 * DEG, 1 * DEG, 2 * DEG, 5 * DEG, 20 * DEG, 90 * DEG};

double foilEnergy() { return nearestTabulatedEnergy(refractiveIndices(FOIL_SUBSTRATE), 8000.0); }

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
 *  The foil's thickness is given in nm, as model_api.h documents for thicknesses.
 */
TEST_P(Analytic_Foil, TransmissionFollowsBeerLambert) {
    const auto [device, foilCase] = GetParam();
    const auto table              = refractiveIndices(foilCase.material);
    const double energy           = nearestTabulatedEnergy(table, foilCase.energy);
    const cplx n                  = refractiveIndexAt(table, energy);
    const double k0               = 2 * PI / wavelength(energy);
    const double d                = 1 / (2 * k0 * n.imag());  // exp(-2 k0 d k) = 1/e at normal incidence

    for (const double theta : {PI / 2, PI / 4}) {
        auto source       = pointSource(10, energy);
        const auto foil   = surface(mirrorAt({0, 0, 100}, theta),
                                    FoilBehavior{.substrate = foilCase.material, .substrateThickness = d * 1e6 /* mm -> nm */, .coating = {}});
        const auto screen = detector(screenAt({0, 0, 200}));

        const auto rays = trace(Beamline{{source, foil, screen}}, device);
        const auto hits = eventsAt(rays, 2);
        ASSERT_EQ(hits.size(), 10u) << "at " << theta << " rad";

        // every ray is the same here, so the first one stands for all
        const double want = std::exp(-2 * k0 * d * normalWaveNumber(n, theta).imag());
        EXPECT_NEAR(intensity(field(rays, hits.front())), want, 1e-4 * want)
            << "grazing " << theta << " rad, " << energy << " eV, d = " << d << " mm";
        for (const int i : hits) {
            const auto dir = direction(rays, i);
            EXPECT_NEAR(dir.x, 0.0, 1e-12);
            EXPECT_NEAR(dir.y, -1.0, 1e-12) << "a parallel slab must not deflect the ray";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_Foil,
                         testing::Combine(testing::ValuesIn(backends()), testing::Values(FoilCase{"Al1000eV", materials::bulk::Al, 1000.0},
                                                                                         FoilCase{"Be500eV", materials::bulk::Be, 500.0})),
                         [](const auto& info) {
                             return backendName(testing::TestParamInfo<DeviceType>(std::get<0>(info.param), info.index)) +
                                    std::get<1>(info.param).name;
                         });

/**
 *  The transmission reference, before anything is traced, in two cases with a closed form:
 *  - a slab of zero thickness is no slab: t_01 t_10 / (1 + r_01 r_10) = 1 by the Stokes relations (t t' = 1 - r^2,
 *    r' = -r), for s and p, so T_0 = 1;
 *  - a slab of vacuum (n = 1) of thickness d only delays the wave: T_0 = exp(i k0 sin theta d).
 *  Both within the round-off of airy.
 */
TEST(Analytic_FoilReference, AiryReducesToClosedForms) {
    const auto table    = refractiveIndices(FOIL_SUBSTRATE);
    const double energy = foilEnergy();
    const cplx n        = refractiveIndexAt(table, energy);
    const double k0     = 2 * PI / wavelength(energy);
    for (const double theta : FOIL_GRAZING) {
        const auto none = airy({n}, {0.0}, theta, energy);
        EXPECT_NEAR(std::abs(none.ts - 1.0), 0, none.roundoff) << theta;
        EXPECT_NEAR(std::abs(none.tp - 1.0), 0, none.roundoff) << theta;
        const double d   = 50e-6;
        const auto vac   = airy({1.0}, {d}, theta, energy);
        const cplx delay = std::exp(cplx(0, k0 * std::sin(theta) * d));
        EXPECT_NEAR(std::abs(vac.ts - delay), 0, vac.roundoff) << theta;
        EXPECT_NEAR(std::abs(vac.tp - delay), 0, vac.roundoff) << theta;
    }
}

class Analytic_FoilStack : public testing::TestWithParam<DeviceType> {};

namespace {

/**
 *  traces `foil` at every angle of FOIL_GRAZING, s and p, and compares the transmitted intensity with the reference
 *  `stack`. Also: s stays s (an isotropic stack does not mix s and p).
 */
void compareWithAiry(const FoilBehavior& foil, const FoilStack& stack, const DeviceType device, const bool fromBehind = false) {
    const double energy = foilEnergy();
    double worst        = 0;
    std::string worstAt;
    for (const bool sPolarized : {true, false}) {
        for (const double theta : FOIL_GRAZING) {
            std::ostringstream at;
            at << std::setprecision(10) << (sPolarized ? "s" : "p") << " at " << theta / DEG << " deg" << (fromBehind ? ", from behind" : "");
            const auto E = transmitted(foil, theta, energy, sPolarized, fromBehind, device);
            if (!E) {
                ADD_FAILURE() << at.str() << ": the ray must be transmitted to the detector";
                continue;
            }
            const auto want  = expectTransmission(stack, theta, energy, sPolarized);
            const double got = intensity(*E);
            EXPECT_NEAR(got, want.T, want.tolerance) << at.str();
            if (sPolarized) { EXPECT_LE(std::norm((*E)[1]) + std::norm((*E)[2]), 1e-12 * (got + 1e-300)) << at.str() << ": s must stay s"; }
            const double ratio = std::abs(got - want.T) / want.tolerance;
            if (ratio > worst) worst = ratio, worstAt = at.str() + ": got " + std::to_string(got) + ", Airy " + std::to_string(want.T);
        }
    }
    std::cerr << "worst deviation " << worst << " tolerances, " << worstAt << "\n";
}

/// the number of angles (s polarization) at which the references `a` and `b` differ beyond both tolerances
int distinguishable(const FoilStack& a, const FoilStack& b) {
    int count = 0;
    for (const double theta : FOIL_GRAZING) {
        const auto x = expectTransmission(a, theta, foilEnergy(), true);
        const auto y = expectTransmission(b, theta, foilEnergy(), true);
        if (std::abs(x.T - y.T) > x.tolerance + y.tolerance) ++count;
    }
    return count;
}

FoilBehavior coatedFoil() {
    return FoilBehavior{.substrate = FOIL_SUBSTRATE, .substrateThickness = FOIL_THICKNESS, .coating = coatingOf(foilCoating())};
}

FoilBehavior bareFoil() { return FoilBehavior{.substrate = FOIL_SUBSTRATE, .substrateThickness = FOIL_THICKNESS, .coating = {}}; }

FoilStack coatedStack() { return foilStackAt(foilCoating(), FOIL_SUBSTRATE, FOIL_THICKNESS, foilEnergy()); }

FoilStack bareStack() { return foilStackAt({}, FOIL_SUBSTRATE, FOIL_THICKNESS, foilEnergy()); }

}  // namespace

/**
 *  A coated foil: 10 nm B4C over 3 nm W on 100 nm silicon at 8 keV (tabulated for silicon; W and B4C interpolated,
 *  their spread in the tolerance). Its transmission is the Airy recursion over the whole stack,
 *  vacuum | B4C | W | Si | vacuum, from grazing angles below W's critical angle, where the W layer reflects most of
 *  the beam, to normal incidence. Tolerances as in expectTransmission.
 *
 *  The coating must be honoured: the test first asserts that the reference of the bare silicon foil differs from the
 *  coated one beyond both tolerances, so a tracer that ignored the coating would fail.
 */
TEST_P(Analytic_FoilStack, CoatedFoilFollowsAiry) {
    const auto device = GetParam();
    const auto stack  = coatedStack();
    ASSERT_GT(distinguishable(stack, bareStack()), 0) << "the coating must matter for the reference, or this test says nothing";
    compareWithAiry(coatedFoil(), stack, device);
}

/**
 *  Reciprocity: between vacuum on both sides a stack transmits the same complex amplitude whichever way it is
 *  crossed, so a ray that meets the foil's other face must be transmitted, not absorbed, with the same field. The
 *  same foil is traced once as placed and once turned by 180 deg about its local z (`transmitted`), at every angle,
 *  s and p, for the coated and the bare foil. The fields at the detector (one frame for both) must agree, and the ray
 *  from behind must also follow the reference.
 *
 *  Tolerance on the field difference: each traced amplitude lies within the round-off bound of airy (`roundoff`) and
 *  the 1e-6 relative margin of expectTransmission (in amplitude 5e-7 |t|) of the exact one, so the two lie within
 *  twice that of each other.
 */
TEST_P(Analytic_FoilStack, BackFaceTransmitsTheSame) {
    const auto device   = GetParam();
    const double energy = foilEnergy();
    struct Case {
        const char* name;
        FoilBehavior foil;
        FoilStack stack;
    };
    const std::vector<Case> cases = {{"coated", coatedFoil(), coatedStack()}, {"bare", bareFoil(), bareStack()}};
    for (const auto& c : cases) {
        SCOPED_TRACE(c.name);
        compareWithAiry(c.foil, c.stack, device, true);
        for (const bool sPolarized : {true, false}) {
            for (const double theta : FOIL_GRAZING) {
                std::ostringstream at;
                at << std::setprecision(10) << (sPolarized ? "s" : "p") << " at " << theta / DEG << " deg";
                const auto front = transmitted(c.foil, theta, energy, sPolarized, false, device);
                const auto back  = transmitted(c.foil, theta, energy, sPolarized, true, device);
                ASSERT_TRUE(front && back) << at.str() << ": both rays must be transmitted";
                const auto res   = airy(indicesOf(c.stack), c.stack.thickness, theta, energy);
                const double tol = 2 * (res.roundoff + 5e-7 * std::abs(sPolarized ? res.ts : res.tp));
                double diff      = 0;
                for (int k = 0; k < 3; ++k) diff += std::norm((*front)[k] - (*back)[k]);
                EXPECT_LE(std::sqrt(diff), tol) << at.str() << ": front " << (*front)[0] << ", " << (*front)[1] << ", " << (*front)[2] << "; back "
                                                << (*back)[0] << ", " << (*back)[1] << ", " << (*back)[2];
            }
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_FoilStack, testing::ValuesIn(backends()), backendName);
