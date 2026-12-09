/**
 *  @file
 *  @brief Helpers of the pipeline layer: beamlines with random sources, and comparing traces event by event.
 *
 *  The order of the events in a Rays is not documented, so traces are compared as sets of events, each identified by
 *  its (path_id, path_event_id).
 */

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>

#include "rayx/rayx.h"
#include "support/Beamline.h"

namespace rayx::test::pipeline {

constexpr double GRAZING = 0.05;  ///< grazing angle of the mirror in the random beamlines [rad]

/// a point source whose origin, angles and energy are all drawn at random
inline PointSource randomPointSource(const int numRays) {
    PointSource source               = pointSource(numRays);
    source.originShiftAlongDirection = 0.0;
    source.rayOrigin                 = {UniformDistribution{0.0, 1.0}, GaussianDistribution{0.0, 0.2}, 0.0};
    source.rayAngle                  = {GaussianDistribution{0.0, 1e-3}, UniformDistribution{0.0, 2e-3}};
    source.rayEnergy                 = UniformDistribution{100.0, 10.0};
    return source;
}

/// a gold mirror at z = 1000 that reflects the beam upwards by 2 * GRAZING
inline SurfaceElement goldMirror() { return surface(mirrorAt({0, 0, 1000}, GRAZING), MirrorBehavior{materials::bulk::Au, {}}); }

/// a detector 1000 mm behind the mirror, perpendicular to the reflected beam
inline SurfaceElement detectorBehindMirror() {
    const double e = 2 * GRAZING;
    return detector(screenAt({0, 1000 * std::sin(e), 1000 + 1000 * std::cos(e)}, e));
}

/// source, mirror, detector
inline Beamline randomBeamline(const Source& source) {
    return Beamline{{std::visit([](const auto& s) -> Object { return s; }, source), goldMirror(), detectorBehindMirror()}};
}

/// a product source with several values in origin x, angle psi and energy, and random-free otherwise
inline ProductSource productSource(const int numRaysPerCombination) {
    ProductSource source{};
    source.globalTransform           = glm::dmat4(1.0);
    source.numRaysPerCombination     = numRaysPerCombination;
    source.originShiftAlongDirection = 0.0;
    source.rayOrigin                 = {ValuesDistribution{.couplingId = std::nullopt, .values = {-0.5, 0.0, 0.5}}, 0.0, 0.0};
    source.rayAngle                  = {0.0, ValuesDistribution{.couplingId = std::nullopt, .values = {-1e-3, 1e-3}}};
    source.rayEnergy                 = ValuesDistribution{.couplingId = std::nullopt, .values = {90.0, 110.0}};
    source.polarization              = horizontalPolarization();
    return source;
}

using EventKey = std::pair<int32_t, int32_t>;  ///< (path_id, path_event_id)

/// index of every event by its key; fails the test if a key appears twice
inline std::map<EventKey, int> indexEvents(const Rays& rays) {
    std::map<EventKey, int> index;
    for (int i = 0; i < rays.size(); ++i) {
        const auto [it, inserted] = index.emplace(EventKey{rays.pathId[i], rays.pathEventId[i]}, i);
        EXPECT_TRUE(inserted) << "the event (path_id " << rays.pathId[i] << ", path_event_id " << rays.pathEventId[i] << ") appears twice";
    }
    return index;
}

namespace detail {

inline bool close(const double a, const double b, const double tol) { return a == b || std::abs(a - b) <= tol * std::max(1.0, std::abs(a)); }
/// the size of a field component within `tol`, and the component as a whole, phase included, within `phaseTol`
inline bool close(const std::complex<double> a, const std::complex<double> b, const double tol, const double phaseTol) {
    return a == b || (close(std::abs(a), std::abs(b), tol) && std::abs(a - b) <= phaseTol * std::max(1.0, std::abs(a)));
}
template <typename T>
bool close(const T& a, const T& b, const double tol, double) {
    if constexpr (std::is_floating_point_v<T>)
        return close(a, b, tol);
    else
        return a == b;
}

/**
 *  the tolerance of the phase of event i's field. A ray's phase is 2 pi times the number of wavelengths in its optical
 *  path, so a difference of one ulp in the path length or the energy shifts it by about eps times that phase, which for
 *  x rays over a few meters is far more than `tol`. 20 ulp are allowed for, but at least `tol`.
 */
inline double phaseTolerance(const Rays& rays, const int i, const double tol) {
    if (tol == 0.0 || rays.opticalPathLength.empty() || rays.energy.empty()) return tol;
    const double waveLength = 1239.841984e-6 / rays.energy[i];  // [mm]
    const double phase      = 2 * std::numbers::pi * rays.opticalPathLength[i] / waveLength;
    return std::max(tol, 20 * std::numeric_limits<double>::epsilon() * phase);
}

template <typename T>
void print(std::ostream& os, const T& v) {
    if constexpr (std::is_floating_point_v<T>) {
        os.precision(17);
        os << v;
    } else if constexpr (std::is_same_v<T, std::complex<double>>) {
        os.precision(17);
        os << v;
    } else {
        os << v;
    }
}

}  // namespace detail

/**
 *  the first difference between two traces compared as sets of events, or "" if there is none. Integer attributes and
 *  event types must be equal, floating point ones within `tol` relative to max(1, |value|) (0: bit identical). The
 *  phase of the electric field is compared within detail::phaseTolerance.
 *  Attributes in `ignore` are not compared.
 */
inline std::string firstDifference(const Rays& a, const Rays& b, const double tol = 0.0, const RayAttrMask ignore = RayAttrMask::Empty) {
    std::ostringstream os;
    if (a.size() != b.size()) {
        os << "different number of events: " << a.size() << " vs " << b.size();
        return os.str();
    }
    const auto ia = indexEvents(a), ib = indexEvents(b);
    for (const auto& [key, i] : ia) {
        const auto it = ib.find(key);
        if (it == ib.end()) {
            os << "event (path_id " << key.first << ", path_event_id " << key.second << ") is missing in the second trace";
            return os.str();
        }
        const int j           = it->second;
        const double phaseTol = detail::phaseTolerance(a, i, tol);
#define X(snake, upper_snake, camel, pascal, type)                                                                                  \
    if (!containsAnyOf(ignore, RayAttrMask::pascal) && !a.camel.empty() && !detail::close(a.camel[i], b.camel[j], tol, phaseTol)) { \
        os << "event (path_id " << key.first << ", path_event_id " << key.second << "): " #upper_snake " differs: ";                \
        detail::print(os, a.camel[i]);                                                                                              \
        os << " vs ";                                                                                                               \
        detail::print(os, b.camel[j]);                                                                                              \
        return os.str();                                                                                                            \
    }
        RAYX_RAY_ATTRS(X)
#undef X
    }
    return "";
}

/// a single ray's events, by path_event_id
inline std::map<int32_t, std::map<int32_t, int>> eventsByPath(const Rays& rays) {
    std::map<int32_t, std::map<int32_t, int>> paths;
    for (int i = 0; i < rays.size(); ++i) paths[rays.pathId[i]][rays.pathEventId[i]] = i;
    return paths;
}

}  // namespace rayx::test::pipeline
