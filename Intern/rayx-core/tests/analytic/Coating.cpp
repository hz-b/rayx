#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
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

constexpr double DEG = PI / 180;
constexpr double EPS = std::numeric_limits<double>::epsilon();

/**
 *  A material evaluated at one energy for the reference: n + ik interpolated linearly from its table, and a bound on
 *  how far any reasonable interpolation of the same table can lie from that.
 *
 *  The materials of a stack are tabulated on different energy grids (the nff files of Au and Si share no point between
 *  1 and 8 keV, W, B, C and Si none either), so a stack cannot be evaluated at an energy tabulated for all of its
 *  materials. Linear interpolation between neighbours e_i < E < e_i+1 misses the true smooth curve f by
 *      t (1 - t) h^2 / 2 |f''|,   h = e_i+1 - e_i, t = (E - e_i) / h,
 *  and f'' is estimated from the three point divided differences at e_i and e_i+1 (the larger of the two). Any other
 *  interpolation that is at least as accurate as linear (linear in another variable, of f1 before dividing by E^2,
 *  splines) lies within the same distance of the true curve, so two schemes differ by at most twice that: `spread`,
 *  separately for the real and the imaginary part. At a tabulated energy the spread is 0. Energies are chosen away
 *  from absorption edges, where f'' would not be meaningful.
 */
struct IndexAt {
    cplx n;
    double spreadRe;
    double spreadIm;
};

IndexAt indexAt(const Material& material, const double energy) {
    const auto table = refractiveIndices(material);
    const auto& e    = table.energies;
    const auto& v    = table.refractiveIndices;
    IndexAt result{refractiveIndexAt(table, energy), 0, 0};
    const auto it = std::lower_bound(e.begin(), e.end(), energy);
    if (it != e.end() && *it == energy) return result;
    const auto i = static_cast<size_t>(it - e.begin()) - 1;  // e[i] < energy < e[i + 1]
    EXPECT_TRUE(i >= 1 && i + 2 < e.size()) << material.formula << ": " << energy << " eV must lie inside the table";
    const auto secondDerivative = [&](const size_t k) {
        const cplx right = (v[k + 1] - v[k]) / (e[k + 1] - e[k]);
        const cplx left  = (v[k] - v[k - 1]) / (e[k] - e[k - 1]);
        return 2.0 * (right - left) / (e[k + 1] - e[k - 1]);
    };
    const cplx a = secondDerivative(i), b = secondDerivative(i + 1);
    const double h = e[i + 1] - e[i], t = (energy - e[i]) / h;
    const double scale = t * (1 - t) * h * h / 2;
    result.spreadRe    = 2 * scale * std::max(std::abs(a.real()), std::abs(b.real()));
    result.spreadIm    = 2 * scale * std::max(std::abs(a.imag()), std::abs(b.imag()));
    return result;
}

/**
 *  A stack at one energy, for the reference: the index of every layer from the vacuum side down, its thickness in mm,
 *  and the substrate. `material` of a layer is an index into `indices` (the last entry is the substrate), so that
 *  layers of the same material share the same interpolation error.
 */
struct Stack {
    std::vector<IndexAt> indices;
    std::vector<size_t> material;  ///< per layer, into indices
    std::vector<double> thickness;  ///< per layer, mm
};

struct ParrattResult {
    cplx rs, rp;
    double roundoff;  ///< bound on the round-off error of either amplitude
};

/**
 *  Parratt's recursion for a stack of sharp interfaces, textbook form (L. G. Parratt, Phys. Rev. 95, 359 (1954)):
 *  media j = 0 (vacuum), 1..N (the layers), N+1 (the substrate, semi-infinite). At grazing angle theta the normal
 *  wave number in medium j is k0 w_j, w_j = sqrt(n_j^2 - cos^2 theta) on the decaying branch (w_0 = sin theta), and
 *  the Fresnel amplitude of the interface j / j+1 is
 *      r_j,j+1 = (q_j - q_j+1) / (q_j + q_j+1),   q_j = w_j (s),  q_j = w_j / n_j^2 (p).
 *  From the substrate up, R_N = r_N,N+1 and
 *      R_j-1 = (r_j-1,j + R_j phi_j) / (1 + r_j-1,j R_j phi_j),   phi_j = exp(2 i k0 w_j d_j),
 *  and R_0 is the amplitude reflectivity of the stack. n = 1 - delta + i beta with Im w > 0 is the convention of the
 *  bare mirror Fresnel test, under which a wave entering a layer decays with depth; phi_j then decays with d_j.
 *
 *  For one interface (no layers) this is the bare Fresnel formula of Optics.h, which the reference test below checks.
 *
 *  Round-off: the dominant loss is the cancellation in n^2 - cos^2 theta, numbers of order 1 whose difference is
 *  |w_j|^2, so w_j carries a relative error of about 2 eps / |w_j|^2, and r_j,j+1, being a ratio of differences of q,
 *  an error of the same order. With a few tens of operations per interface (bounded by 32 eps each) and N + 1
 *  interfaces, and each recursion step dividing by |1 + r R phi|, the amplitude is good to
 *      (N + 1) 32 eps / min |w_j|^2 / min |1 + r R phi|,
 *  which is `roundoff`. Reflectivities R = |r|^2 then hold to 2 |r| roundoff + roundoff^2.
 */
ParrattResult parratt(const std::vector<cplx>& n, const std::vector<double>& thickness, const double theta, const double energy) {
    // n: vacuum excluded, layers then substrate; thickness: one per layer
    const double k0 = 2 * PI / wavelength(energy);
    const size_t N  = thickness.size();
    std::vector<cplx> w(N + 2), n2(N + 2);
    w[0]          = std::sin(theta);
    n2[0]         = 1;
    double minW2  = std::norm(w[0]);
    for (size_t j = 1; j < N + 2; ++j) {
        w[j]  = normalWaveNumber(n[j - 1], theta);
        n2[j] = n[j - 1] * n[j - 1];
        minW2 = std::min(minW2, std::norm(w[j]));
    }
    double minDen = 1;
    const auto run = [&](const bool p) {
        const auto q = [&](const size_t j) { return p ? w[j] / n2[j] : w[j]; };
        const auto r = [&](const size_t j) { return (q(j) - q(j + 1)) / (q(j) + q(j + 1)); };  // interface j / j+1
        cplx R = r(N);
        for (size_t j = N; j >= 1; --j) {
            const cplx phi = std::exp(cplx(0, 2 * k0 * thickness[j - 1]) * w[j]);
            const cplx den = 1.0 + r(j - 1) * R * phi;
            minDen         = std::min(minDen, std::abs(den));
            R              = (r(j - 1) + R * phi) / den;
        }
        return R;
    };
    ParrattResult result{run(false), run(true), 0};
    result.roundoff = static_cast<double>(N + 1) * 32 * EPS / minW2 / minDen;
    return result;
}

std::vector<cplx> indicesOf(const Stack& stack, const int perturbed = -1, const cplx delta = 0) {
    std::vector<cplx> n;
    for (const auto m : stack.material) n.push_back(stack.indices[m].n + (static_cast<int>(m) == perturbed ? delta : 0));
    const auto sub = stack.indices.size() - 1;
    n.push_back(stack.indices[sub].n + (static_cast<int>(sub) == perturbed ? delta : 0));
    return n;
}

/**
 *  The reflectivity the reference predicts for one polarization, and how far a correct tracer may lie from it:
 *  - round-off, see parratt;
 *  - interpolation: every material's n moved by its spread (real and imaginary part separately, first order), the
 *    changes of R added up in magnitude;
 *  - 1e-6 R, the margin the bare mirror test grants for two double precision evaluations of the same closed form
 *    (different but equivalent algebra; well above the round-off estimate, far below any physical effect tested).
 */
struct Expectation {
    double R;
    double tolerance;
};

Expectation expectReflectivity(const Stack& stack, const double theta, const double energy, const bool sPolarized) {
    const auto R = [&](const int m, const cplx delta) {
        const auto res = parratt(indicesOf(stack, m, delta), stack.thickness, theta, energy);
        return std::norm(sPolarized ? res.rs : res.rp);
    };
    const auto nominal = parratt(indicesOf(stack), stack.thickness, theta, energy);
    const cplx r       = sPolarized ? nominal.rs : nominal.rp;
    const double want  = std::norm(r);
    double tol         = 2 * std::abs(r) * nominal.roundoff + nominal.roundoff * nominal.roundoff + 1e-6 * want;
    for (size_t m = 0; m < stack.indices.size(); ++m) {
        const auto& idx = stack.indices[m];
        if (idx.spreadRe > 0) tol += std::abs(R(static_cast<int>(m), cplx(idx.spreadRe, 0)) - want);
        if (idx.spreadIm > 0) tol += std::abs(R(static_cast<int>(m), cplx(0, idx.spreadIm)) - want);
    }
    return {want, tol};
}

struct Layer {
    Material material;
    double thicknessNm;
};

/// the reference stack for `layers` on `substrate` at `energy`
Stack stackAt(const std::vector<Layer>& layers, const Material& substrate, const double energy) {
    Stack stack;
    std::vector<Material> distinct;
    const auto indexOf = [&](const Material& m) {
        for (size_t k = 0; k < distinct.size(); ++k)
            if (distinct[k].formula == m.formula && distinct[k].density == m.density) return k;
        distinct.push_back(m);
        stack.indices.push_back(indexAt(m, energy));
        return distinct.size() - 1;
    };
    for (const auto& layer : layers) {
        stack.material.push_back(indexOf(layer.material));
        stack.thickness.push_back(layer.thicknessNm * 1e-6);  // nm -> mm
    }
    // the substrate goes last, even if a layer is made of the same material: it is a separate entry
    distinct.push_back(substrate);
    stack.indices.push_back(indexAt(substrate, energy));
    return stack;
}

Coating coatingOf(const std::vector<Layer>& layers) {
    Coating coating;
    for (const auto& l : layers) coating.push_back(CoatingLayer{.material = l.material, .thickness = l.thicknessNm, .roughness = 0.0});
    return coating;
}

/**
 *  rays from the origin down onto a horizontal mirror 1 mm below, one per combination of grazing angle and energy; with
 *  the mirror horizontal, a ray emitted at psi meets it at grazing angle psi (as in Reflectivity.cpp)
 */
Rays traceMirror(const MirrorBehavior& behavior, const std::vector<double>& grazing, const std::vector<double>& energies,
                 const LocalElectricField polarization, const DeviceType device) {
    const auto source = productSource({0.0}, grazing, energies, polarization);
    const auto mirror = surface(horizontalAt({0, -1, 0}), behavior);
    return trace(Beamline{{source, mirror}}, device);
}

/// one traced reflection: grazing angle, energy, field
struct Hit {
    double theta;
    double energy;
    ElectricField E;
};

std::vector<Hit> hitsOf(const Rays& rays) {
    const auto emitted = emissionEventByPath(rays);
    std::vector<Hit> result;
    for (const int i : eventsAt(rays, 1)) result.push_back({psiOf(direction(rays, emitted.at(rays.pathId[i]))), rays.energy[i], field(rays, i)});
    std::sort(result.begin(), result.end(), [](const Hit& a, const Hit& b) { return a.energy != b.energy ? a.energy < b.energy : a.theta < b.theta; });
    return result;
}

std::vector<double> sweep(const double from, const double to, const double step) {
    std::vector<double> result;
    for (int i = 0; from + i * step <= to + 1e-12 * step; ++i) result.push_back(from + i * step);
    return result;
}

/// a periodic multilayer: `periods` bilayers of absorber over spacer, absorber facing vacuum
std::vector<Layer> bilayers(const int periods, const Layer& absorber, const Layer& spacer) {
    std::vector<Layer> layers;
    for (int i = 0; i < periods; ++i) layers.push_back(absorber), layers.push_back(spacer);
    return layers;
}

const Layer W12{materials::thin::W, 1.2};
const Layer B4C18{materials::thin::BoronCarbide, 1.8};
const Material SUBSTRATE = materials::bulk::Si;

/**
 *  traces `layers` on `substrate` at the given angles and energy, both polarizations, and compares every reflection
 *  with Parratt. Returns the number of failures; `worst` gets the largest deviation in units of its tolerance.
 */
int compareWithParratt(const std::vector<Layer>& layers, const Material& substrate, const std::vector<double>& grazing,
                       const std::vector<double>& energies, const DeviceType device, double& worst, std::string& worstAt, const bool report) {
    int failures = 0;
    worst        = 0;
    for (const bool sPolarized : {true, false}) {
        const auto rays = traceMirror(MirrorBehavior{substrate, coatingOf(layers)}, grazing, energies,
                                      sPolarized ? horizontalPolarization() : verticalPolarization(), device);
        const auto hits = hitsOf(rays);
        if (hits.size() != grazing.size() * energies.size()) {
            if (report) ADD_FAILURE() << "every ray must reach the mirror: " << hits.size() << " of " << grazing.size() * energies.size();
            worstAt = "rays missing";
            return failures + 1;
        }
        for (const auto& hit : hits) {
            const auto stack     = stackAt(layers, substrate, hit.energy);
            const auto want      = expectReflectivity(stack, hit.theta, hit.energy, sPolarized);
            const double got     = intensity(hit.E);
            const double ratio   = std::abs(got - want.R) / want.tolerance;
            std::ostringstream os;
            os << std::setprecision(10) << (sPolarized ? "s" : "p") << " at " << hit.theta / DEG << " deg, " << hit.energy << " eV: got " << got
               << ", Parratt " << want.R << ", tolerance " << want.tolerance;
            const std::string at = os.str();
            if (ratio > worst) worst = ratio, worstAt = at;
            if (ratio > 1) {
                ++failures;
                if (report) ADD_FAILURE() << at;
            }
            if (sPolarized) {
                const double leak = std::norm(hit.E[1]) + std::norm(hit.E[2]);
                if (leak > 1e-12 * (got + 1e-300)) {
                    ++failures;
                    if (report) ADD_FAILURE() << at << ": s must stay s, leak " << leak;
                }
            }
        }
    }
    return failures;
}

}  // namespace

/**
 *  The reference itself, before anything is traced: Parratt with no layer, and with a layer of the substrate's own
 *  material of any thickness, is the bare Fresnel amplitude of Optics.h (which the bare mirror test confirms against
 *  the tracer). A layer of vacuum (n = 1) shifts only the phase, by exp(2 i k0 sin theta d), and leaves |r|^2 alone.
 *  All within the round-off of parratt.
 */
TEST(Analytic_CoatingReference, ParrattReducesToFresnel) {
    const auto table    = refractiveIndices(materials::bulk::Au);
    const double energy = nearestTabulatedEnergy(table, 8000.0);
    const cplx n        = refractiveIndexAt(table, energy);
    for (const double theta : {0.2 * DEG, 0.5 * DEG, 1 * DEG, 4 * DEG, 30 * DEG}) {
        const auto bare = parratt({n}, {}, theta, energy);
        EXPECT_NEAR(std::abs(bare.rs - fresnelRs(n, theta)), 0, bare.roundoff);
        EXPECT_NEAR(std::abs(bare.rp - fresnelRp(n, theta)), 0, bare.roundoff);
        const auto same = parratt({n, n}, {30e-6}, theta, energy);
        EXPECT_NEAR(std::abs(same.rs - fresnelRs(n, theta)), 0, same.roundoff) << theta;
        EXPECT_NEAR(std::abs(same.rp - fresnelRp(n, theta)), 0, same.roundoff) << theta;
        const auto vac = parratt({1.0, n}, {30e-6}, theta, energy);
        EXPECT_NEAR(std::abs(vac.rs), std::abs(fresnelRs(n, theta)), vac.roundoff) << theta;
        EXPECT_NEAR(std::abs(vac.rp), std::abs(fresnelRp(n, theta)), vac.roundoff) << theta;
    }
}

class Analytic_Coating : public testing::TestWithParam<DeviceType> {};

/**
 *  A single film: 30 nm of gold (sputtered density) on silicon. Its reflectivity is the Airy formula, which is Parratt
 *  with one layer: the reflections of the top and the bottom interface interfere, with Kiessig fringes of period
 *  lambda / (2 d) in theta above the critical angle (0.15 deg at 8 keV, 1.2 deg at 1 keV). The sweep, 0.1 deg to 4
 *  deg in steps of 0.05 deg, crosses gold's critical angle and several fringes at each energy. Energies near 1, 4.5
 *  and 8 keV, away from the M edges of gold (2.2 - 3.4 keV) and the K edge of silicon (1.84 keV), each a tabulated
 *  energy of gold; silicon is interpolated and carries the interpolation spread of `indexAt` in the tolerance.
 *
 *  The plane of incidence is vertical, so horizontal polarization at the source is s and vertical is p, as in the bare
 *  mirror test; a unit field comes back with |E|^2 = |r_s|^2 resp. |r_p|^2, and s stays pure s (an isotropic stack
 *  does not mix s and p).
 */
TEST_P(Analytic_Coating, SingleFilmFollowsAiry) {
    const auto device = GetParam();
    const auto gold   = refractiveIndices(materials::thin::Au);
    std::vector<double> energies;
    for (const double e : {1000.0, 4500.0, 8000.0}) energies.push_back(nearestTabulatedEnergy(gold, e));
    double worst = 0;
    std::string worstAt;
    compareWithParratt({{materials::thin::Au, 30.0}}, SUBSTRATE, sweep(0.1 * DEG, 4 * DEG, 0.05 * DEG), energies, device, worst, worstAt, true);
    std::cerr << "worst deviation " << worst << " tolerances, " << worstAt << "\n";
}

/**
 *  A layer of thickness 0 is no layer: the two interfaces coincide, and (r01 + r12) / (1 + r01 r12) = r02 is an
 *  identity of the Fresnel amplitudes, for s and for p. So the reflected field must be the bare substrate's, complex
 *  amplitude and all, to round-off. The round-off bound is the one of parratt for the one layer stack at that angle
 *  (both evaluations are double precision of the same physics; the bound covers the cancellation in w and the division
 *  by 1 + r01 r12). Tabulated energies of silicon are used, so the bare and coated rays see the same substrate index.
 */
TEST_P(Analytic_Coating, ZeroThicknessLayerIsBareSubstrate) {
    const auto device = GetParam();
    const auto si     = refractiveIndices(SUBSTRATE);
    std::vector<double> energies;
    for (const double e : {300.0, 1000.0, 3000.0, 8000.0}) energies.push_back(nearestTabulatedEnergy(si, e));
    const std::vector<double> grazing = {0.2 * DEG, 0.5 * DEG, 1 * DEG, 2 * DEG, 4 * DEG, 8 * DEG, 15 * DEG, 30 * DEG};

    for (const bool sPolarized : {true, false}) {
        const auto pol    = sPolarized ? horizontalPolarization() : verticalPolarization();
        const auto bare   = hitsOf(traceMirror(MirrorBehavior{SUBSTRATE, {}}, grazing, energies, pol, device));
        const auto coated = hitsOf(traceMirror(MirrorBehavior{SUBSTRATE, coatingOf({{materials::thin::Au, 0.0}})}, grazing, energies, pol, device));
        ASSERT_EQ(bare.size(), grazing.size() * energies.size());
        ASSERT_EQ(coated.size(), bare.size());
        for (size_t k = 0; k < bare.size(); ++k) {
            ASSERT_EQ(bare[k].theta, coated[k].theta);
            ASSERT_EQ(bare[k].energy, coated[k].energy);
            const auto stack = stackAt({{materials::thin::Au, 0.0}}, SUBSTRATE, bare[k].energy);
            const double tol = parratt(indicesOf(stack), stack.thickness, bare[k].theta, bare[k].energy).roundoff;
            double diff      = 0;
            for (int c = 0; c < 3; ++c) diff += std::norm(coated[k].E[c] - bare[k].E[c]);
            EXPECT_LE(std::sqrt(diff), tol) << (sPolarized ? "s" : "p") << " at " << bare[k].theta / DEG << " deg, " << bare[k].energy << " eV";
        }
    }
}

/**
 *  A periodic multilayer within 16 layers: 8 bilayers of W (1.2 nm) over B4C (1.8 nm), W facing vacuum, period
 *  Lambda = 3 nm, on silicon, at the tabulated energy of tungsten nearest 8 keV (below its L edges at 10.2 keV, far
 *  above the K edges of B and C). The sweep from 0.2 to 2.2 deg in steps of 0.01 deg crosses the total reflection
 *  plateau, the Kiessig fringes of the stack and the first Bragg peak (about 1.53 deg); the whole curve must follow
 *  Parratt for s and p, and s stays s. Tolerances as in expectReflectivity.
 */
TEST_P(Analytic_Coating, MultilayerFollowsParratt) {
    const auto device   = GetParam();
    const double energy = nearestTabulatedEnergy(refractiveIndices(materials::thin::W), 8000.0);
    double worst        = 0;
    std::string worstAt;
    compareWithParratt(bilayers(8, W12, B4C18), SUBSTRATE, sweep(0.2 * DEG, 2.2 * DEG, 0.01 * DEG), {energy}, device, worst, worstAt, true);
    std::cerr << "worst deviation " << worst << " tolerances, " << worstAt << "\n";
}

/**
 *  The first Bragg peak of the same 8 bilayers, against the refraction corrected Bragg law
 *      m lambda = 2 Lambda sin theta sqrt(1 - 2 delta_bar / sin^2 theta),  i.e.  sin^2 theta_B = (m lambda / 2 Lambda)^2 + 2 delta_bar,
 *  delta_bar = (d_W delta_W + d_B4C delta_B4C) / Lambda, which is Bragg's law for the wave vector inside the stack,
 *  refracted by its mean index.
 *
 *  Bound on |theta_max - theta_B|, the angle of the largest traced R against the closed form:
 *  - the sweep: steps of 0.002 deg, so the sampled maximum is within half a step, 1.7e-5 rad, of the true one;
 *  - the approximation: the closed form is the centre of the kinematic peak of N periods,
 *    |sum_k exp(i k x)|^2 = sin^2(N x / 2) / sin^2(x / 2), x = 2 Lambda k0 sqrt(sin^2 theta - 2 delta_bar). What moves the
 *    maximum off that centre is a slowly varying envelope g multiplying it (the bilayer's form factor, the 1 / sin^4
 *    of the interface amplitudes, absorption, the substrate's reflection added to the stack's). Near the peak,
 *    ln of the N period sum falls as -(N^2 - 1) (x - 2 pi)^2 / 12, so an envelope of logarithmic slope s = d ln g / dx
 *    moves the maximum by s * 6 / (N^2 - 1) in x. Every envelope factor here varies on the scale of x itself
 *    (1 / sin^4 theta gives |s| = 4 / x, the form factor sin^2(Gamma x / 2) at Gamma = 0.4 gives |s| = cot(0.4 pi) <
 *    0.33, absorption and the substrate less), so |s| <= 4 / x + 1 = 1.64 at x = 2 pi, and the shift is at most
 *    1.64 * 6 / 63 = 0.156 in x, theta_B * 0.156 / (2 pi) in theta (dx / x = dtheta / theta near the peak up to
 *    the refraction term, a 7 % correction, also included): 7e-4 rad.
 *  - dynamical effects (the stack's own multiple reflections) are second order in the per period amplitude, here
 *    N |r_period| ~ 0.15, so they shift the peak by a few % of its width, inside the bound above.
 *  The refraction correction itself is 8.6e-4 rad, only a little above this bound, so with 8 periods this check alone
 *  barely separates the corrected law from the plain one (the plain law is not excluded by it); what pins the peak
 *  down is the comparison of the whole curve with Parratt above.
 *
 *  delta_bar comes from the interpolated indices of W and B4C; their spread (`indexAt`, 3e-4 of delta for B4C, 0 for
 *  W at its tabulated energy) moves theta_B by less than 1e-7 rad, negligible against the bound.
 */
TEST_P(Analytic_Coating, MultilayerPeakAtBraggAngle) {
    const auto device   = GetParam();
    const double energy = nearestTabulatedEnergy(refractiveIndices(materials::thin::W), 8000.0);
    const double lambda = wavelength(energy);
    const double Lambda = (W12.thicknessNm + B4C18.thicknessNm) * 1e-6;
    const double dW = 1 - indexAt(W12.material, energy).n.real(), dB = 1 - indexAt(B4C18.material, energy).n.real();
    const double deltaBar = (W12.thicknessNm * dW + B4C18.thicknessNm * dB) / (W12.thicknessNm + B4C18.thicknessNm);
    const double sinB     = std::sqrt(std::pow(lambda / (2 * Lambda), 2) + 2 * deltaBar);
    const double thetaB   = std::asin(sinB);

    const double step = 0.002 * DEG;
    const auto rays   = traceMirror(MirrorBehavior{SUBSTRATE, coatingOf(bilayers(8, W12, B4C18))}, sweep(1.3 * DEG, 1.8 * DEG, step), {energy},
                                    horizontalPolarization(), device);
    const auto hits   = hitsOf(rays);
    ASSERT_FALSE(hits.empty());
    const auto best = std::max_element(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return intensity(a.E) < intensity(b.E); });

    const int N            = 8;
    const double x         = 2 * PI;
    const double slope     = 4 / x + 1;
    const double shiftX    = slope * 6 / (N * N - 1);
    const double bound     = step / 2 + 1.07 * thetaB * shiftX / x;
    const double plainBragg = std::asin(lambda / (2 * Lambda));
    std::cerr << "peak " << best->theta / DEG << " deg (R = " << intensity(best->E) << "), corrected Bragg " << thetaB / DEG << " deg, plain "
              << plainBragg / DEG << " deg, bound " << bound << " rad\n";
    EXPECT_NEAR(best->theta, thetaB, bound) << "plain Bragg would be " << plainBragg << " rad";
}

/**
 *  The order of the layers is observed: the same 8 bilayers with B4C facing vacuum instead of W (the coating vector
 *  reversed) is a different stack, whose curve must follow Parratt of the reversed stack. And the two traced curves
 *  must differ: at the Bragg peak region the reversed stack's top layer is the weak scatterer, and Parratt predicts a
 *  difference far above both tolerances; the test asserts the reference difference first so it cannot pass vacuously.
 */
TEST_P(Analytic_Coating, ReversedLayerOrderFollowsParratt) {
    const auto device   = GetParam();
    const double energy = nearestTabulatedEnergy(refractiveIndices(materials::thin::W), 8000.0);
    auto layers         = bilayers(8, W12, B4C18);
    std::reverse(layers.begin(), layers.end());
    const auto grazing = sweep(0.2 * DEG, 2.2 * DEG, 0.01 * DEG);
    double worst       = 0;
    std::string worstAt;
    compareWithParratt(layers, SUBSTRATE, grazing, {energy}, device, worst, worstAt, true);
    std::cerr << "worst deviation " << worst << " tolerances, " << worstAt << "\n";

    // the two orders differ, beyond their tolerances
    const auto forward  = hitsOf(traceMirror(MirrorBehavior{SUBSTRATE, coatingOf(bilayers(8, W12, B4C18))}, grazing, {energy}, horizontalPolarization(), device));
    const auto reversed = hitsOf(traceMirror(MirrorBehavior{SUBSTRATE, coatingOf(layers)}, grazing, {energy}, horizontalPolarization(), device));
    ASSERT_EQ(forward.size(), reversed.size());
    int distinguishable = 0, predicted = 0;
    for (size_t k = 0; k < forward.size(); ++k) {
        const auto a = expectReflectivity(stackAt(bilayers(8, W12, B4C18), SUBSTRATE, energy), forward[k].theta, energy, true);
        const auto b = expectReflectivity(stackAt(layers, SUBSTRATE, energy), reversed[k].theta, energy, true);
        if (std::abs(a.R - b.R) > a.tolerance + b.tolerance) {
            ++predicted;
            if (std::abs(intensity(forward[k].E) - intensity(reversed[k].E)) > a.tolerance + b.tolerance) ++distinguishable;
        }
    }
    ASSERT_GT(predicted, 0) << "Parratt must tell the two orders apart, or this check says nothing";
    EXPECT_EQ(distinguishable, predicted) << "the traced curves must differ wherever Parratt says they do";
}

/**
 *  Normal incidence. Head on there is no plane of incidence: s and p are not distinguishable, r_p = -r_s for every
 *  stack (Parratt at theta = 90 deg, where q_j = w_j = n_j for s and q_j = 1 / n_j for p), and every transverse field
 *  comes back with |E|^2 = |r_s|^2 |E_in|^2 (see Polarization.cpp, `reflect`). So the reflected field must be finite
 *  and its intensity Parratt's at 90 deg, for horizontal and vertical polarization alike, with the tolerances of
 *  expectReflectivity.
 *
 *  Two geometries, since exactly head on is a degenerate direction for anything that builds the plane of incidence
 *  from a cross product:
 *  - nearly: the horizontal mirror below the source and a ray emitted at psi = 90 deg, whose direction is
 *    (0, -1, cos(pi / 2)), a round-off away from the normal;
 *  - exactly: a ray emitted straight ahead, (0, 0, 1) to the bit, onto a mirror 1 mm ahead that faces the source.
 *  Stacks: the bare substrate, the single gold film and the 8 bilayer W / B4C multilayer of the tests above.
 */
TEST_P(Analytic_Coating, NormalIncidenceFollowsParratt) {
    const auto device = GetParam();

    glm::dmat4 facingSource(1.0);
    facingSource[1] = glm::dvec4(0, 0, -1, 0);  // the surface normal points back at the source
    facingSource[2] = glm::dvec4(0, 1, 0, 0);
    facingSource[3] = glm::dvec4(0, 0, 1, 1);

    struct Geometry {
        const char* name;
        glm::dmat4 mirror;
        double psi;
    };
    const std::vector<Geometry> geometries = {{"nearly head on", horizontalAt({0, -1, 0}), PI / 2}, {"exactly head on", facingSource, 0.0}};

    struct Case {
        const char* name;
        std::vector<Layer> layers;
        double energy;
    };
    const std::vector<Case> cases = {
        {"bare", {}, nearestTabulatedEnergy(refractiveIndices(SUBSTRATE), 8000.0)},
        {"30 nm Au", {{materials::thin::Au, 30.0}}, nearestTabulatedEnergy(refractiveIndices(materials::thin::Au), 8000.0)},
        {"8 bilayers W / B4C", bilayers(8, W12, B4C18), nearestTabulatedEnergy(refractiveIndices(materials::thin::W), 8000.0)},
    };

    for (const auto& geometry : geometries) {
        for (const auto& c : cases) {
            const auto stack = stackAt(c.layers, SUBSTRATE, c.energy);
            for (const bool sPolarized : {true, false}) {
                const auto source = productSource({0.0}, {geometry.psi}, {c.energy}, sPolarized ? horizontalPolarization() : verticalPolarization());
                const auto mirror = surface(geometry.mirror, MirrorBehavior{SUBSTRATE, coatingOf(c.layers)});
                const auto rays   = trace(Beamline{{source, mirror}}, device);
                const auto hits   = eventsAt(rays, 1);
                const std::string at = std::string(geometry.name) + ", " + c.name + ", " + (sPolarized ? "horizontal" : "vertical");
                ASSERT_EQ(hits.size(), 1u) << at << ": the ray must reach the mirror";

                const auto E = field(rays, hits[0]);
                for (int k = 0; k < 3; ++k) ASSERT_TRUE(std::isfinite(E[k].real()) && std::isfinite(E[k].imag())) << at << ": field component " << k;

                const auto want = expectReflectivity(stack, PI / 2, c.energy, true);
                EXPECT_NEAR(intensity(E), want.R, want.tolerance) << at;
            }
        }
    }
}

/**
 *  A realistic multilayer: 20 bilayers W / B4C (40 layers), the same checks against Parratt as for 8 bilayers.
 *
 *  A stack this deep is where a kernel that bounds the number of layers would overflow, undefined behaviour that may
 *  crash the process. So the trace and the comparison run in a death test child: a crash fails only this test, and
 *  the child prints its worst deviation to stderr, so a failure is diagnosable. The child exits with 0 only if every
 *  reflection matched.
 */
TEST_P(Analytic_Coating, TwentyBilayersFollowParratt) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto device   = GetParam();
    const double energy = nearestTabulatedEnergy(refractiveIndices(materials::thin::W), 8000.0);
    EXPECT_EXIT(
        {
            double worst = 0;
            std::string worstAt;
            const int failures = compareWithParratt(bilayers(20, W12, B4C18), SUBSTRATE, sweep(0.2 * DEG, 2.2 * DEG, 0.01 * DEG), {energy}, device,
                                                    worst, worstAt, false);
            std::cerr << failures << " failures, worst deviation " << worst << " tolerances, " << worstAt << std::endl;
            std::exit(failures == 0 ? 0 : 1);
        },
        testing::ExitedWithCode(0), "");
}

INSTANTIATE_TEST_SUITE_P(, Analytic_Coating, testing::ValuesIn(backends()), backendName);
