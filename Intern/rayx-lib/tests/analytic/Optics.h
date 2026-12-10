/**
 *  @file
 *  @brief Closed forms of x-ray optics for the analytic tests: wavelengths, refractive indices from the material
 *  database, the Fresnel equations, and small statistics on traced rays.
 *
 *  Everything here is textbook physics, written independently of rayx's kernel.
 */

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <vector>

#include "rayx/detail/Material/Nff.h"
#include "rayx/rayx.h"
#include "support/Beamline.h"

namespace rayx::test::analytic {

using cplx = std::complex<double>;

/// h c in eV mm (CODATA 2018: 1239.84198 eV nm)
constexpr double HC_EV_MM = 1.239841984e-3;

/// the vacuum wavelength of a photon of `energy` eV, in mm
inline double wavelength(const double energy) { return HC_EV_MM / energy; }

/// n + ik of `material` over energy, as the builtin database tabulates it
inline detail::MaterialRefractiveIndices refractiveIndices(const Material& material) {
    return detail::getBuiltinScatteringFactorDatabase()->getRefractiveIndices(material);
}

/**
 *  the tabulated energy closest to `energy`. The analytic tests evaluate materials only at tabulated energies, so that
 *  the expectation does not depend on how anyone interpolates between them.
 */
inline double nearestTabulatedEnergy(const detail::MaterialRefractiveIndices& table, const double energy) {
    const auto it = std::lower_bound(table.energies.begin(), table.energies.end(), energy);
    if (it == table.energies.begin()) return *it;
    if (it == table.energies.end()) return table.energies.back();
    return (*it - energy) < (energy - *(it - 1)) ? *it : *(it - 1);
}

/// n + ik at a tabulated energy, linear in between (only ever called at tabulated energies, see above)
inline cplx refractiveIndexAt(const detail::MaterialRefractiveIndices& table, const double energy) {
    const auto& e = table.energies;
    const auto it = std::lower_bound(e.begin(), e.end(), energy);
    const auto i  = static_cast<size_t>(it - e.begin());
    if (it != e.end() && *it == energy) return table.refractiveIndices[i];
    if (i == 0 || i == e.size()) return table.refractiveIndices[std::min(i, e.size() - 1)];
    const double t = (energy - e[i - 1]) / (e[i] - e[i - 1]);
    return table.refractiveIndices[i - 1] * (1 - t) + table.refractiveIndices[i] * t;
}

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

inline IndexAt indexAt(const Material& material, const double energy) {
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

/// sqrt(n^2 - cos^2(theta)), the normal component of the wave vector in the medium over k0, on the decaying branch
inline cplx normalWaveNumber(const cplx n, const double grazing) {
    const double c = std::cos(grazing);
    cplx w         = std::sqrt(n * n - c * c);
    if (w.imag() < 0) w = -w;  // a wave entering an absorbing medium decays into it
    return w;
}

/**
 *  Fresnel amplitude reflectivity for s polarization (E perpendicular to the plane of incidence) from vacuum onto a
 *  half space of index n, at grazing angle theta (incidence angle from the normal pi/2 - theta):
 *  r_s = (sin theta - w) / (sin theta + w), w = sqrt(n^2 - cos^2 theta)
 */
inline cplx fresnelRs(const cplx n, const double grazing) {
    const double s = std::sin(grazing);
    const cplx w   = normalWaveNumber(n, grazing);
    return (s - w) / (s + w);
}

/// the same for p polarization (E in the plane of incidence): r_p = (n^2 sin theta - w) / (n^2 sin theta + w)
inline cplx fresnelRp(const cplx n, const double grazing) {
    const double s = std::sin(grazing);
    const cplx w   = normalWaveNumber(n, grazing);
    return (n * n * s - w) / (n * n * s + w);
}

/// the slope of the least squares line through (x_i, y_i)
inline double fitSlope(const std::vector<double>& x, const std::vector<double>& y) {
    double mx = 0, my = 0;
    for (size_t i = 0; i < x.size(); ++i) mx += x[i], my += y[i];
    mx /= static_cast<double>(x.size());
    my /= static_cast<double>(y.size());
    double sxy = 0, sxx = 0;
    for (size_t i = 0; i < x.size(); ++i) sxy += (x[i] - mx) * (y[i] - my), sxx += (x[i] - mx) * (x[i] - mx);
    return sxy / sxx;
}

/// root mean square deviation from the mean
inline double rms(const std::vector<double>& v) {
    double m = 0;
    for (const auto x : v) m += x;
    m /= static_cast<double>(v.size());
    double s = 0;
    for (const auto x : v) s += (x - m) * (x - m);
    return std::sqrt(s / static_cast<double>(v.size()));
}

/// for every event at `objectId`, the index of its ray's emission event (event 0 of the same path)
inline std::map<int, int> emissionEventByPath(const Rays& rays) {
    std::map<int, int> result;
    for (int i = 0; i < rays.size(); ++i)
        if (rays.eventType[i] == EventType::Emitted) result[rays.pathId[i]] = i;
    return result;
}

/// the horizontal angle phi of a direction (dx, dy, dz) = (cos psi sin phi, -sin psi, cos psi cos phi)
inline double phiOf(const glm::dvec3 d) { return std::atan2(d.x, d.z); }
/// the vertical angle psi of the same direction
inline double psiOf(const glm::dvec3 d) { return std::asin(-d.y); }

/// a product source at the origin emitting one ray per combination of the given angles and energies
inline ProductSource productSource(const std::vector<double>& phis, const std::vector<double>& psis, const std::vector<double>& energies,
                                   const LocalElectricField polarization) {
    ProductSource source{};
    source.globalTransform           = glm::dmat4(1.0);
    source.numRaysPerCombination     = 1;
    source.originShiftAlongDirection = 0.0;
    source.rayOrigin                 = {0.0, 0.0, 0.0};
    source.rayAngle                  = {ValuesDistribution{.couplingId = std::nullopt, .values = phis},
                                        ValuesDistribution{.couplingId = std::nullopt, .values = psis}};
    source.rayEnergy                 = ValuesDistribution{.couplingId = std::nullopt, .values = energies};
    source.polarization              = polarization;
    return source;
}

/// a translation of the identity frame: a horizontal surface, normal up, at `position`
inline glm::dmat4 horizontalAt(const glm::dvec3 position) {
    glm::dmat4 m(1.0);
    m[3] = glm::dvec4(position, 1);
    return m;
}

}  // namespace rayx::test::analytic
