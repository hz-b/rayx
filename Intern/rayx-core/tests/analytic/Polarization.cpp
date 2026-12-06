#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>
#include <map>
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
 *  h c in eV mm for the propagation phase: h and c are exact in the SI, hc = 1.239841984332...e-6 eV m, here cut after
 *  13 digits, a relative error below 1e-12. (Optics.h's HC_EV_MM, 1.239841984e-3, is 3e-10 off: fine for wavelengths,
 *  too coarse for a phase k L of 1e6 rad.)
 */
constexpr double HC_EV_MM_EXACT = 1.239841984332e-3;

using CVec = std::array<cplx, 3>;

// ---- complex 3 vectors ----

/// a real direction or field in the frame of `m`, rotated into the global frame
glm::dvec3 toGlobalDir(const glm::dmat4& m, const glm::dvec3 d) { return glm::dvec3(m * glm::dvec4(d, 0.0)); }

CVec toGlobalField(const glm::dmat4& m, const ElectricField& e) {
    const auto re = toGlobalDir(m, {e[0].real(), e[1].real(), e[2].real()});
    const auto im = toGlobalDir(m, {e[0].imag(), e[1].imag(), e[2].imag()});
    return {cplx(re.x, im.x), cplx(re.y, im.y), cplx(re.z, im.z)};
}

/// e . v, bilinear (no conjugation): the component of a complex field along a real unit vector
cplx along(const CVec& e, const glm::dvec3 v) { return e[0] * v.x + e[1] * v.y + e[2] * v.z; }

/// a v + b w for real vectors v, w
CVec combine(const cplx a, const glm::dvec3 v, const cplx b, const glm::dvec3 w) {
    return {a * v.x + b * w.x, a * v.y + b * w.y, a * v.z + b * w.z};
}

CVec scaled(const cplx a, const CVec& e) { return {a * e[0], a * e[1], a * e[2]}; }

double norm(const CVec& e) { return std::sqrt(std::norm(e[0]) + std::norm(e[1]) + std::norm(e[2])); }

double distance(const CVec& a, const CVec& b) {
    return std::sqrt(std::norm(a[0] - b[0]) + std::norm(a[1] - b[1]) + std::norm(a[2] - b[2]));
}

/**
 *  the helicity of a field travelling along the unit vector k: h = k . Im(E* x E). For E = a e1 + b e2 with
 *  (e1, e2, k) right-handed, E* x E = (a* b - a b*) k, so h = 2 Im(a* b): +|E|^2 and -|E|^2 for the two circular
 *  states, 0 for every linear one. It needs no basis, so it compares handedness across a reflection.
 */
double helicity(const CVec& e, const glm::dvec3 k) {
    const cplx x = std::conj(e[1]) * e[2] - std::conj(e[2]) * e[1];
    const cplx y = std::conj(e[2]) * e[0] - std::conj(e[0]) * e[2];
    const cplx z = std::conj(e[0]) * e[1] - std::conj(e[1]) * e[0];
    return k.x * x.imag() + k.y * y.imag() + k.z * z.imag();
}

std::string str(const CVec& e) {
    std::ostringstream os;
    os.precision(12);
    os << "(" << e[0] << ", " << e[1] << ", " << e[2] << ")";
    return os.str();
}

// ---- the reference: Fresnel in 3D ----

/**
 *  The reflection of a plane wave with field E travelling along the unit vector kIn at a sharp interface of unit normal
 *  `normal` (pointing to the vacuum side), onto a half space of index n.
 *
 *  Basis: s = (kIn x normal) / |kIn x normal|, perpendicular to the plane of incidence and the same for both waves;
 *  p = s x k by the same rule for each wave, pIn = s x kIn, pOut = s x kOut, kOut = kIn - 2 (kIn . normal) normal.
 *  The sign of s drops out: s appears twice in the s term (projection and recomposition), and flips pIn and pOut
 *  together in the p term. Then
 *      E_out = r_s (E . s) s + r_p (E . pIn) pOut
 *  with r_s, r_p of Optics.h at the grazing angle theta, sin theta = -kIn . normal.
 *
 *  Why this r_p belongs to this basis: at normal incidence kOut = -kIn, so pOut = s x kOut = -pIn, and the formula
 *  gives r_p = (n^2 - n) / (n^2 + n) = (1 - n) / (1 + n) = -r_s. The p term is then r_p (E . pIn) pOut =
 *  (-r_s)(E . pIn)(-pIn) = r_s (E . pIn) pIn, so every transverse field comes back as r_s E: at normal incidence s and
 *  p are not distinguishable, and the formula must not distinguish them -- it does not, in this basis. (With pOut
 *  defined as +pIn instead, the same r_p would turn E into r_s times its mirror image in the s axis, which is not
 *  rotationally symmetric about the normal.) The reference test below also checks the perfect conductor limit.
 *
 *  At exactly normal incidence kIn x normal vanishes; any s perpendicular to the normal then does, by the symmetry just
 *  shown.
 */
struct Reflection {
    CVec field;
    glm::dvec3 kOut, s, pIn, pOut;
    cplx rs, rp;
    double theta;
    double roundoff;  ///< bound on the round-off of the field, see fieldRoundoff
};

/**
 *  The round-off any double precision evaluation of the same closed form may have, relative to |E|: Fresnel
 *  amplitudes lose most in the cancellation n^2 - cos^2 theta between numbers of order 1, whose difference is |w|^2,
 *  and in sin theta + w; the bound of Coating.cpp's Parratt recursion for one interface, 32 eps / min(|w|^2,
 *  sin^2 theta), covers both (a few tens of operations at <= 32 eps each, divided by the smallest squared normal wave
 *  number). The basis vectors come from a cross product of length cos theta, normalized: a few eps / cos theta each,
 *  and the field passes through three of them: 16 eps / cos theta. Frames rotated between element and global coordinates
 *  add a few eps more (8 eps).
 */
double fieldRoundoff(const cplx n, const double theta) {
    const double s  = std::sin(theta);
    const cplx w    = normalWaveNumber(n, theta);
    const double c  = std::max(std::cos(theta), 1e-3);
    return 32 * EPS / std::min(std::norm(w), s * s) + 16 * EPS / c + 8 * EPS;
}

Reflection reflect(const CVec& E, const glm::dvec3 kIn, const glm::dvec3 normal, const cplx n) {
    Reflection r;
    const double cosToNormal = glm::dot(kIn, normal);  // -sin theta
    r.theta                  = std::asin(std::clamp(-cosToNormal, -1.0, 1.0));
    r.kOut                   = kIn - 2.0 * cosToNormal * normal;
    glm::dvec3 s             = glm::cross(kIn, normal);
    if (glm::length(s) < 1e-9) s = glm::cross(normal, std::abs(normal.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0));
    r.s        = glm::normalize(s);
    r.pIn      = glm::cross(r.s, kIn);
    r.pOut     = glm::cross(r.s, r.kOut);
    r.rs       = fresnelRs(n, r.theta);
    r.rp       = fresnelRp(n, r.theta);
    r.field    = combine(r.rs * along(E, r.s), r.s, r.rp * along(E, r.pIn), r.pOut);
    r.roundoff = fieldRoundoff(n, r.theta);
    return r;
}

// ---- tracing ----

/**
 *  One reflection seen twice. The same source is traced once onto the mirror and once onto a detector with the same
 *  transform: the detector records the incident ray where the mirror reflects it, same point, same optical path length
 *  (a detector only records, Invariant_Transmission.DetectorsDoNotChangeRays). So `incident` carries exactly the
 *  propagation phase that the mirror's incident wave has, and the reflected field must be the Fresnel reflection of
 *  it -- with no wavelength constant or phase convention in between. The propagation phase convention itself is pinned
 *  separately, by IncidentPhaseFollowsTheDocumentedConvention.
 *
 *  Everything global: the recorded fields and directions are in the element's frame (README), and are rotated out
 *  with its globalTransform.
 */
struct Hit {
    double energy;
    glm::dvec3 kIn;        ///< recorded at the detector
    glm::dvec3 kOut;       ///< recorded at the mirror
    glm::dvec3 normal;     ///< the mirror's local +y, global
    CVec incident;         ///< recorded at the detector
    CVec reflected;        ///< recorded at the mirror
    double pathMirror, pathDetector;
};

std::vector<Hit> traceHits(const ProductSource& source, const glm::dmat4& transform, const Material& substrate, const DeviceType device) {
    const auto mirrorRays   = trace(Beamline{{source, surface(transform, MirrorBehavior{substrate, {}})}}, device);
    const auto detectorRays = trace(Beamline{{source, detector(transform)}}, device);

    std::map<int, int> atDetector;
    for (const int j : eventsAt(detectorRays, 1)) atDetector[detectorRays.pathId[j]] = j;

    const glm::dvec3 normal = glm::normalize(toGlobalDir(transform, {0, 1, 0}));
    std::vector<Hit> hits;
    for (const int i : eventsAt(mirrorRays, 1)) {
        const auto it = atDetector.find(mirrorRays.pathId[i]);
        if (it == atDetector.end()) {
            ADD_FAILURE() << "path " << mirrorRays.pathId[i] << " hits the mirror but not the detector in its place";
            continue;
        }
        const int j = it->second;
        hits.push_back(Hit{
            .energy       = mirrorRays.energy[i],
            .kIn          = toGlobalDir(transform, direction(detectorRays, j)),
            .kOut         = toGlobalDir(transform, direction(mirrorRays, i)),
            .normal       = normal,
            .incident     = toGlobalField(transform, field(detectorRays, j)),
            .reflected    = toGlobalField(transform, field(mirrorRays, i)),
            .pathMirror   = mirrorRays.opticalPathLength[i],
            .pathDetector = detectorRays.opticalPathLength[j],
        });
        EXPECT_EQ(mirrorRays.energy[i], detectorRays.energy[j]) << "the same source must give the same rays";
    }
    return hits;
}


/// the wave number 2 pi / lambda in 1/mm of a photon of `energy` eV
double waveNumber(const double energy) { return 2 * PI * energy / HC_EV_MM_EXACT; }

/**
 *  How far the traced field may lie from the reference, relative to |E_in|:
 *  - fieldRoundoff, the Fresnel amplitudes and the basis;
 *  - the propagation phase: the tracer advances the phase by k L, k L up to ~1e8 rad here, which double precision
 *    carries to a few eps relative; and the two traces (mirror, detector) may find the same intersection a few ulp
 *    apart. 16 eps k L bounds both (L the larger recorded optical path length). The mirrors are placed 0.01 mm from the
 *    source so that this stays below 1e-6 rad even at 8 keV and 0.2 deg (L = 2.9 mm).
 *  Absolute in the field, since |r_s|, |r_p| <= 1.
 */
double fieldTolerance(const Hit& h, const Reflection& r) {
    const double L = std::max(std::abs(h.pathMirror), std::abs(h.pathDetector));
    return (r.roundoff + 16 * EPS * waveNumber(h.energy) * L) * norm(h.incident);
}

std::string describe(const Hit& h, const Reflection& r, const cplx n) {
    std::ostringstream os;
    os.precision(10);
    os << "theta " << r.theta / DEG << " deg, " << h.energy << " eV, n = " << n << ", r_s = " << r.rs << ", r_p = " << r.rp;
    return os.str();
}

/**
 *  the traced reflection of `h` against the reference: law of reflection, the same optical path at mirror and
 *  detector, and the full complex field. On a mismatch the message gives both fields and the complex factor between
 *  them, which tells a global phase (|c| = 1, c not 1) from a basis sign or a conjugation (no single factor).
 */
Reflection expectFresnelField(const Hit& h, const cplx n, const std::string& label) {
    const auto r     = reflect(h.incident, h.kIn, h.normal, n);
    const double tol = fieldTolerance(h, r);
    const auto at    = label + " at " + describe(h, r, n);
    EXPECT_NEAR(glm::length(h.kOut - r.kOut), 0.0, 1e-12) << at << ": law of reflection";
    EXPECT_NEAR(h.pathMirror, h.pathDetector, 16 * EPS * std::max(1.0, std::abs(h.pathDetector)))
        << at << ": mirror and detector in its place must see the same optical path";
    const double d = distance(h.reflected, r.field);
    if (d > tol) {
        const cplx c = [&] {
            cplx num = 0;
            double den = 0;
            for (int j = 0; j < 3; ++j) num += std::conj(r.field[j]) * h.reflected[j], den += std::norm(r.field[j]);
            return den > 0 ? num / den : cplx(0);
        }();
        ADD_FAILURE() << at << "\n  incident  " << str(h.incident) << "\n  recorded  " << str(h.reflected) << "\n  expected  "
                      << str(r.field) << "\n  |recorded - expected| = " << d << " > " << tol << "; best factor recorded/expected "
                      << c << " (|c| " << std::abs(c) << ", arg " << std::arg(c) / DEG << " deg), residual after it "
                      << distance(h.reflected, scaled(c, r.field)) << "\n  recorded s, p: " << along(h.reflected, r.s) << ", "
                      << along(h.reflected, r.pOut) << "; expected " << along(r.field, r.s) << ", " << along(r.field, r.pOut);
    }
    return r;
}

/**
 *  a source at the origin emitting at the given downward angles psi and energies; with a horizontal mirror 0.01 mm
 *  below (`horizontalMirror`) a ray at psi meets it at grazing angle psi, as in Reflectivity.cpp
 */
ProductSource downwards(const std::vector<double>& grazing, const std::vector<double>& energies, const LocalElectricField polarization) {
    return productSource({0.0}, grazing, energies, polarization);
}
const glm::dmat4 horizontalMirror = horizontalAt({0, -0.01, 0});

const std::vector<double> GRAZING = {0.2 * DEG, 0.5 * DEG, 1 * DEG, 2 * DEG, 4 * DEG, 8 * DEG, 15 * DEG, 30 * DEG};

std::vector<double> tabulated(const Material& material, const std::vector<double>& near) {
    const auto table = refractiveIndices(material);
    std::vector<double> result;
    for (const double e : near) result.push_back(nearestTabulatedEnergy(table, e));
    return result;
}

const double INV_SQRT2 = 1 / std::sqrt(2.0);

struct MaterialCase {
    const char* name;
    Material material;
    friend void PrintTo(const MaterialCase& c, std::ostream* os) { *os << c.name; }
};

}  // namespace

// ---- the reference, before anything is traced ----

/**
 *  The 3D reflection formula against limits it must reproduce, at random-ish transverse fields and several angles:
 *  - perfect conductor, n -> infinity (n = 1e9 (1 + i)): r_s -> -1, r_p -> +1, and the total field E_in + E_out has
 *    no component tangential to the surface. r_s + 1 = 2 sin theta / (sin theta + w) and r_p - 1 = -2 w / (n^2 sin
 *    theta + w) are O(1 / (|n| sin theta)), so the tangential field is bounded by 4 / (|n| sin theta) |E|.
 *  - normal incidence: every transverse field comes back as r_s E (the derivation at `reflect`), to round-off.
 *  - vacuum, n = 1: no reflection, to the round-off of fieldRoundoff (w = sqrt(1 - cos^2 theta) cancels down to
 *    sin theta, so this is the case that bound is made for: ~eps / sin^2 theta).
 *  - intensity: |E_out|^2 = |r_s|^2 |E . s|^2 + |r_p|^2 |E . pIn|^2, the |E|^2 the bare mirror test checks; and
 *    E_out is transverse to kOut. Round-off: 1e-14 on unit fields (a few tens of operations).
 */
TEST(Analytic_PolarizationReference, ReflectionFormulaLimits) {
    const glm::dvec3 normal(0, 1, 0);
    const std::vector<CVec> fields = {
        {cplx(1, 0), 0, 0}, {0, cplx(0.3, 0.1), cplx(0.2, -0.7)}, {cplx(0.6, 0.2), cplx(-0.1, 0.4), cplx(0.3, 0.5)}};
    for (const double theta : {0.2 * DEG, 2 * DEG, 30 * DEG, 70 * DEG}) {
        for (const double azimuth : {0.0, 0.7, 2.0}) {
            const glm::dvec3 kIn(std::cos(theta) * std::sin(azimuth), -std::sin(theta), std::cos(theta) * std::cos(azimuth));
            for (auto E : fields) {
                // make E transverse to kIn
                const cplx l = along(E, kIn);
                for (int j = 0; j < 3; ++j) E[j] -= l * kIn[j];
                const auto pec = reflect(E, kIn, normal, cplx(1e9, 1e9));
                EXPECT_NEAR(std::abs(pec.rs + 1.0), 0.0, 4 / (1e9 * std::sin(theta)));
                EXPECT_NEAR(std::abs(pec.rp - 1.0), 0.0, 4 / (1e9 * std::sin(theta)));
                const CVec total = {E[0] + pec.field[0], E[1] + pec.field[1], E[2] + pec.field[2]};
                EXPECT_NEAR(std::abs(total[0]), 0.0, 4 / (1e9 * std::sin(theta)) * norm(E)) << "tangential x, theta " << theta;
                EXPECT_NEAR(std::abs(total[2]), 0.0, 4 / (1e9 * std::sin(theta)) * norm(E)) << "tangential z, theta " << theta;

                const auto vac = reflect(E, kIn, normal, 1.0);
                EXPECT_NEAR(norm(vac.field), 0.0, vac.roundoff * norm(E)) << "vacuum, theta " << theta;

                const cplx n = cplx(1 - 3e-3, 2e-4);
                const auto r = reflect(E, kIn, normal, n);
                const double want = std::norm(r.rs) * std::norm(along(E, r.s)) + std::norm(r.rp) * std::norm(along(E, r.pIn));
                EXPECT_NEAR(norm(r.field) * norm(r.field), want, 1e-14);
                EXPECT_NEAR(std::abs(along(r.field, r.kOut)), 0.0, 1e-14);
            }
        }
    }
    const glm::dvec3 down(0, -1, 0);
    const CVec E = {cplx(0.6, 0.2), 0, cplx(0.3, -0.5)};
    for (const cplx n : {cplx(1 - 3e-3, 2e-4), cplx(0.9, 0.3), cplx(1e9, 1e9)}) {
        const auto r = reflect(E, down, normal, n);
        EXPECT_NEAR(std::abs(r.rp + r.rs), 0.0, 1e-14) << n;
        EXPECT_NEAR(distance(r.field, scaled(r.rs, E)), 0.0, 1e-14) << n << ": normal incidence must not tell s from p";
    }
}

/**
 *  The two handedness statements the circular test makes, checked on the closed form. In the basis (s, p = s x k),
 *  s x p = -k, so h = -2 Im(A* B) for E = A s + B p, and after reflection h_out = -2 Im(conj(r_s) r_p A* B). A circular
 *  field has A* B purely imaginary, so h_out / h_in = Re(conj(r_s) r_p): the helicity keeps its sign iff
 *  |arg(r_p / r_s)| < 90 deg.
 *  - For |1 - n^2| << sin^2 theta (far above the critical angle), expanding w = sqrt(sin^2 theta - (1 - n^2)) gives
 *    r_s = (1 - n^2) / (4 sin^2 theta), r_p = r_s cos 2 theta: the helicity reverses for theta > 45 deg, the
 *    familiar mirror reversal at normal incidence (r_p = -r_s, see `reflect`).
 *  - Below the critical angle theta_c = sqrt(2 delta) (only where delta > 0; silicon near its L edge at 100 eV has
 *    delta < 0 and no total reflection): with n^2 = 1 - e, r_p - r_s = -2 e sin theta w / ((sin theta + w)(n^2 sin
 *    theta + w)) and (sin theta - w)(sin theta + w) = e, so r_p / r_s = 1 - 2 sin theta w (1 + O(e)). For theta <
 *    theta_c / 2, |w| < theta_c, so |2 sin theta w| < theta_c^2 << 1: the helicity is kept. Grazing reflection barely
 *    turns the wave (kOut ~ kIn, pOut ~ pIn) and reflects both modes alike. (Above theta_c, w ~ sin theta, and the
 *    same expression gives the cos 2 theta of the first case.)
 */
TEST(Analytic_PolarizationReference, HelicityLimits) {
    for (const auto& material : {materials::bulk::Au, materials::bulk::Si}) {
        const auto table = refractiveIndices(material);
        for (const double energy : tabulated(material, {100.0, 1000.0, 8000.0})) {
            const cplx n      = refractiveIndexAt(table, energy);
            const auto factor = [&](const double theta) { return (std::conj(fresnelRs(n, theta)) * fresnelRp(n, theta)).real(); };
            if (n.real() < 1) {
                const double thc = std::sqrt(2 * (1 - n.real()));
                EXPECT_GT(factor(thc / 2), 0.0) << material.formula << " " << energy << " eV, theta_c " << thc;
            }
            EXPECT_LT(factor(60 * DEG), 0.0) << material.formula << " " << energy << " eV";
            EXPECT_LT(factor(80 * DEG), 0.0) << material.formula << " " << energy << " eV";
        }
    }
}

// ---- traced ----

class Analytic_Polarization : public testing::TestWithParam<std::tuple<DeviceType, MaterialCase>> {};

/**
 *  (a) Pure s and pure p. A horizontal bare mirror, rays coming down at grazing angles from 0.2 to 30 deg, energies
 *  near 100 eV to 8 keV at tabulated points (no interpolation enters), both sides of the critical angle. The plane of
 *  incidence is vertical, so horizontal input is s and vertical input is p. The recorded field must be the Fresnel
 *  reflection of the incident field in amplitude and phase: E_out = r_s E_in for s, r_p (E_in . pIn) pOut for p (see
 *  `reflect` for the basis). Tolerance: fieldTolerance.
 */
TEST_P(Analytic_Polarization, SAndPKeepAmplitudeAndPhase) {
    const auto [device, materialCase] = GetParam();
    const auto table                  = refractiveIndices(materialCase.material);
    const auto energies               = tabulated(materialCase.material, {100.0, 300.0, 1000.0, 3000.0, 8000.0});
    for (const bool sPolarized : {true, false}) {
        const auto hits = traceHits(downwards(GRAZING, energies, sPolarized ? horizontalPolarization() : verticalPolarization()),
                                    horizontalMirror, materialCase.material, device);
        ASSERT_EQ(hits.size(), GRAZING.size() * energies.size()) << "every ray reaches the mirror";
        for (const auto& h : hits) {
            const auto r = expectFresnelField(h, refractiveIndexAt(table, h.energy), sPolarized ? "s" : "p");
            // the input is pure: the other mode carries nothing in, so (by round-off) nothing out
            EXPECT_NEAR(std::abs(along(h.incident, sPolarized ? r.pIn : r.s)), 0.0, 8 * EPS) << "the source field is pure "
                                                                                              << (sPolarized ? "s" : "p");
        }
    }
}

/**
 *  (b1) Linear polarization at 45 deg, field (1, 1) / sqrt 2: equal s and p in phase (up to the basis sign of p, which
 *  the ratios below divide out). The reflection turns it into the ellipse of r_s and r_p: the full field must be the
 *  Fresnel one (as in (a)), and the quantities a user derives from it must follow:
 *      rho = (E_p,out / E_s,out) / (E_p,in / E_s,in) = r_p / r_s,
 *  i.e. the retardance arg(rho) = arg(r_p / r_s) and the amplitude ratio |rho| = |r_p / r_s|. E_s = E . s, E_p =
 *  E . pIn resp. E . pOut. Tolerance: each component is good to t = fieldTolerance, so rho is good to
 *  t (1/|E_s,out| + 1/|E_p,out| + 1/|E_s,in| + 1/|E_p,in|) relative, and its argument to the same in rad (for small t).
 */
TEST_P(Analytic_Polarization, DiagonalBecomesTheFresnelEllipse) {
    const auto [device, materialCase] = GetParam();
    const auto table                  = refractiveIndices(materialCase.material);
    const auto energies               = tabulated(materialCase.material, {100.0, 1000.0, 8000.0});
    const LocalElectricField diagonal = {cplx(INV_SQRT2, 0), cplx(INV_SQRT2, 0)};
    const auto hits                   = traceHits(downwards(GRAZING, energies, diagonal), horizontalMirror, materialCase.material, device);
    ASSERT_EQ(hits.size(), GRAZING.size() * energies.size());
    for (const auto& h : hits) {
        const cplx n = refractiveIndexAt(table, h.energy);
        const auto r = expectFresnelField(h, n, "45 deg linear");
        const cplx sIn = along(h.incident, r.s), pIn = along(h.incident, r.pIn);
        const cplx sOut = along(h.reflected, r.s), pOut = along(h.reflected, r.pOut);
        const cplx rho  = (pOut / sOut) / (pIn / sIn);
        const cplx want = r.rp / r.rs;
        const double t  = fieldTolerance(h, r);
        const double rel = t * (1 / std::abs(sOut) + 1 / std::abs(pOut) + 1 / std::abs(sIn) + 1 / std::abs(pIn));
        const auto at    = describe(h, r, n);
        EXPECT_NEAR(std::remainder(std::arg(rho) - std::arg(want), 2 * PI), 0.0, rel) << at << ": retardance arg(r_p / r_s)";
        EXPECT_NEAR(std::abs(rho), std::abs(want), rel * std::abs(want)) << at << ": amplitude ratio |r_p / r_s|";
    }
}

/**
 *  (b2) A mirror rolled about the beam axis. The beam runs along +z; the mirror, 0.01 mm downstream, is tilted to
 *  grazing angle theta (support's mirrorAt) and then rotated by the roll angle about z, which turns its plane of
 *  incidence away from the vertical by that angle. Horizontal (and vertical) input is then a mix of s and p for the
 *  mirror (pure p at 90 deg roll), and the output must be the s/p decomposition of `reflect` -- plain geometry plus
 *  Fresnel. Tolerance: fieldTolerance.
 */
TEST_P(Analytic_Polarization, RolledMirrorMixesSAndP) {
    const auto [device, materialCase] = GetParam();
    const auto table                  = refractiveIndices(materialCase.material);
    const auto energies               = tabulated(materialCase.material, {100.0, 1000.0, 8000.0});
    for (const double roll : {30 * DEG, 90 * DEG, 135 * DEG}) {
        glm::dmat4 rotZ(1.0);
        rotZ[0] = glm::dvec4(std::cos(roll), std::sin(roll), 0, 0);
        rotZ[1] = glm::dvec4(-std::sin(roll), std::cos(roll), 0, 0);
        for (const double theta : {0.5 * DEG, 2 * DEG, 10 * DEG}) {
            const auto transform = rotZ * mirrorAt({0, 0, 0.01}, theta);
            for (const auto& [name, pol] : {std::pair{"horizontal", horizontalPolarization()}, std::pair{"vertical", verticalPolarization()}}) {
                const auto hits = traceHits(productSource({0.0}, {0.0}, energies, pol), transform, materialCase.material, device);
                ASSERT_EQ(hits.size(), energies.size()) << "roll " << roll / DEG << " deg, theta " << theta / DEG << " deg";
                for (const auto& h : hits) {
                    std::ostringstream label;
                    label << name << ", roll " << roll / DEG << " deg";
                    const auto r = expectFresnelField(h, refractiveIndexAt(table, h.energy), label.str());
                    EXPECT_NEAR(r.theta, theta, 1e-12) << label.str() << ": the geometry gives the intended grazing angle";
                }
            }
        }
    }
}

/**
 *  (c) Circular input, (1, i) / sqrt 2 and (1, -i) / sqrt 2 in the source frame. The full field must be the Fresnel
 *  one (as in (a)); and the handedness, in a form that needs no basis: the helicity h = k . Im(E* x E) after reflection
 *  must be h_out = -2 Im(conj(r_s) r_p conj(E_in . s) (E_in . pIn)) (see HelicityLimits), in sign and value. Angles up to
 *  80 deg, to reach the reversal.
 *
 *  And the two intuitive cases, which HelicityLimits derives from the closed form: below half the critical angle the
 *  helicity keeps its sign (grazing reflection hardly turns the wave), and from 60 deg on (r_p / r_s ~ cos 2 theta < 0)
 *  it reverses, as at a mirror at normal incidence.
 *
 *  This pins rayx's own documented convention (e^{i(k.r - omega t)}, n = 1 - delta + i beta). It bears on an open
 *  question about the sign of circular polarization in RAY-UI, which this test does not settle.
 *
 *  Tolerance on h: |E| <= 1 and each field good to t = fieldTolerance, so h, bilinear in E, is good to 2 t (|E_out| +
 *  t) + 4 eps |E_out|^2.
 */
TEST_P(Analytic_Polarization, CircularHandednessFollowsFresnel) {
    const auto [device, materialCase] = GetParam();
    const auto table                  = refractiveIndices(materialCase.material);
    const auto energies               = tabulated(materialCase.material, {100.0, 1000.0, 8000.0});
    std::vector<double> grazing       = GRAZING;
    grazing.push_back(60 * DEG);
    grazing.push_back(80 * DEG);
    for (const double handed : {1.0, -1.0}) {
        const LocalElectricField circular = {cplx(INV_SQRT2, 0), cplx(0, handed * INV_SQRT2)};
        const auto hits = traceHits(downwards(grazing, energies, circular), horizontalMirror, materialCase.material, device);
        ASSERT_EQ(hits.size(), grazing.size() * energies.size());
        int preserved = 0, reversed = 0;
        for (const auto& h : hits) {
            const cplx n   = refractiveIndexAt(table, h.energy);
            const auto r   = expectFresnelField(h, n, handed > 0 ? "(1, i)" : "(1, -i)");
            const auto at  = describe(h, r, n) + (handed > 0 ? ", (1, i)" : ", (1, -i)");
            const double t = fieldTolerance(h, r);

            const double hIn  = helicity(h.incident, h.kIn);
            const double hOut = helicity(h.reflected, h.kOut);
            const double want = -2 * (std::conj(r.rs) * r.rp * std::conj(along(h.incident, r.s)) * along(h.incident, r.pIn)).imag();
            const double eOut = norm(h.reflected);
            EXPECT_NEAR(std::abs(hIn), norm(h.incident) * norm(h.incident), 1e-14) << at << ": the input is circular";
            EXPECT_NEAR(hOut, want, 2 * t * (eOut + t) + 4 * EPS * eOut * eOut) << at << ": helicity after reflection";
            EXPECT_EQ(hOut > 0, want > 0) << at << ": handedness, h_out " << hOut << ", Fresnel " << want;

            const bool totalReflection = n.real() < 1;  // delta > 0, see HelicityLimits
            if (totalReflection && r.theta < std::sqrt(2 * (1 - n.real())) / 2) {
                ++preserved;
                EXPECT_GT(hOut * hIn, 0.0) << at << ": below the critical angle the helicity is kept";
            }
            if (r.theta >= 60 * DEG - 1e-9) {
                ++reversed;
                EXPECT_LT(hOut * hIn, 0.0) << at << ": near normal incidence the helicity reverses";
            }
        }
        EXPECT_GT(preserved, 0) << "the sweep must reach below half the critical angle";
        EXPECT_GT(reversed, 0);
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_Polarization,
                         testing::Combine(testing::ValuesIn(backends()),
                                          testing::Values(MaterialCase{"Au", materials::bulk::Au}, MaterialCase{"Si", materials::bulk::Si})),
                         [](const auto& info) {
                             return backendName(testing::TestParamInfo<DeviceType>(std::get<0>(info.param), info.index)) +
                                    std::get<1>(info.param).name;
                         });

class Analytic_PolarizationPhase : public testing::TestWithParam<DeviceType> {};

/**
 *  The propagation phase follows the documented convention e^{i(k.r - omega t)}: between emission and a detector across
 *  the beam the field is multiplied by exp(+i k dL), dL the growth of the recorded optical path length.
 *  (Invariant_Transmission.FieldPhaseFollowsOpticalPath leaves the sign open; this fixes it. With the other sign the
 *  Fresnel amplitudes above would have to be conjugated, so the two tests together pin the contract.)
 *
 *  A detector 0.1 mm downstream, energies near 100 eV, 1 keV, 8 keV, and the source's field as recorded at emission
 *  (source frame = global frame here). Tolerance in phase: k dL <= 4e6 rad, so the 1e-12 truncation of hc gives 4e-6
 *  rad and round-off of k dL (16 eps relative) 1.4e-9 rad; the amplitude may not change beyond round-off, 1e-14. Each
 *  case must tell the two signs apart, i.e. 2 k dL must not be within that tolerance of a multiple of 2 pi.
 */
TEST_P(Analytic_PolarizationPhase, IncidentPhaseFollowsTheDocumentedConvention) {
    const auto device                 = GetParam();
    const auto energies               = tabulated(materials::bulk::Au, {100.0, 1000.0, 8000.0});
    const LocalElectricField elliptic = {cplx(0.6, 0.0), cplx(0.0, 0.8)};
    const auto source                 = productSource({0.0}, {0.0}, energies, elliptic);
    const auto rays                   = trace(Beamline{{source, detector(screenAt({0, 0, 0.1}))}}, device);
    const auto emitted                = emissionEventByPath(rays);
    const auto hits                   = eventsAt(rays, 1);
    ASSERT_EQ(hits.size(), energies.size());
    const glm::dmat4 screen = screenAt({0, 0, 0.1});
    for (const int i : hits) {
        const int e        = emitted.at(rays.pathId[i]);
        const CVec E0      = toGlobalField(glm::dmat4(1.0), field(rays, e));
        const CVec E1      = toGlobalField(screen, field(rays, i));
        const double kdl   = waveNumber(rays.energy[i]) * (rays.opticalPathLength[i] - rays.opticalPathLength[e]);
        const double tol   = kdl * (1e-12 + 16 * EPS) + 1e-14;
        const cplx c       = [&] {
            cplx num = 0;
            for (int j = 0; j < 3; ++j) num += std::conj(E0[j]) * E1[j];
            return num / (norm(E0) * norm(E0));
        }();
        std::ostringstream at;
        at.precision(12);
        at << rays.energy[i] << " eV, k dL " << kdl << " rad: E1 / E0 = " << c << ", arg " << std::arg(c);
        ASSERT_GT(std::abs(std::remainder(2 * kdl, 2 * PI)), 2 * tol) << at.str() << ": this case cannot tell the signs apart";
        EXPECT_NEAR(distance(E1, scaled(c, E0)), 0.0, 1e-14) << at.str() << ": free flight keeps the polarization";
        EXPECT_NEAR(std::abs(c), 1.0, 1e-14) << at.str();
        EXPECT_NEAR(std::remainder(std::arg(c) - kdl, 2 * PI), 0.0, tol)
            << at.str() << "; e^{-ikL} would leave " << std::remainder(std::arg(c) + kdl, 2 * PI);
    }
}

INSTANTIATE_TEST_SUITE_P(, Analytic_PolarizationPhase, testing::ValuesIn(backends()), backendName);
