/**
 *  @file
 *  @brief Helpers for the invariant layer: grouping events into paths, moving points and directions between frames,
 *  and a few spread-out sources and beamlines.
 */

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <vector>

#include "support/Backends.h"
#include "support/Beamline.h"

namespace rayx::test::invariant {

/// the events of each path, by path id, sorted by path_event_id
inline std::map<int, std::vector<int>> groupPaths(const Rays& rays) {
    std::map<int, std::vector<int>> paths;
    for (int i = 0; i < rays.size(); ++i) paths[rays.pathId[i]].push_back(i);
    for (auto& [id, events] : paths)
        std::sort(events.begin(), events.end(), [&](const int a, const int b) { return rays.pathEventId[a] < rays.pathEventId[b]; });
    return paths;
}

inline glm::dvec3 toGlobalPoint(const glm::dmat4& m, const glm::dvec3 p) { return glm::dvec3(m * glm::dvec4(p, 1.0)); }
inline glm::dvec3 toGlobalDir(const glm::dmat4& m, const glm::dvec3 d) { return glm::dvec3(m * glm::dvec4(d, 0.0)); }
inline glm::dvec3 toLocalPoint(const glm::dmat4& m, const glm::dvec3 p) { return glm::dvec3(glm::inverse(m) * glm::dvec4(p, 1.0)); }
inline glm::dvec3 toLocalDir(const glm::dmat4& m, const glm::dvec3 d) { return glm::dvec3(glm::inverse(m) * glm::dvec4(d, 0.0)); }

/// the mirror image of direction `in` at a surface of unit normal `n`
inline glm::dvec3 reflect(const glm::dvec3 in, const glm::dvec3 n) { return in - 2.0 * glm::dot(in, n) * n; }

/// a rotation by `angle` about the unit vector `axis` (Rodrigues), followed by a translation
inline glm::dmat4 rigidMotion(const glm::dvec3 axisIn, const double angle, const glm::dvec3 translation) {
    const glm::dvec3 k = glm::normalize(axisIn);
    const double c = std::cos(angle), s = std::sin(angle), t = 1 - c;
    glm::dmat4 m(1.0);
    // glm is column major: m[col][row]
    m[0] = glm::dvec4(t * k.x * k.x + c, t * k.x * k.y + s * k.z, t * k.x * k.z - s * k.y, 0);
    m[1] = glm::dvec4(t * k.x * k.y - s * k.z, t * k.y * k.y + c, t * k.y * k.z + s * k.x, 0);
    m[2] = glm::dvec4(t * k.x * k.z + s * k.y, t * k.y * k.z - s * k.x, t * k.z * k.z + c, 0);
    m[3] = glm::dvec4(translation, 1);
    return m;
}

/// a source whose rays spread in origin, angle and energy, with an elliptical polarization of unit intensity
inline PointSource spreadSource(const int numRays, const glm::dmat4& transform = glm::dmat4(1.0), const double angleWidth = 0.004,
                                const double energy = 100.0, const double energyWidth = 10.0) {
    PointSource source{};
    source.globalTransform           = transform;
    source.numRays                   = numRays;
    source.originShiftAlongDirection = 0.0;
    source.rayOrigin                 = {GaussianDistribution{0.0, 0.1}, GaussianDistribution{0.0, 0.1}, 0.0};
    source.rayAngle                  = {UniformDistribution{0.0, angleWidth}, UniformDistribution{0.0, angleWidth / 2}};
    source.rayEnergy                 = UniformDistribution{energy, energyWidth};
    source.polarization              = {std::complex<double>(0.6, 0.0), std::complex<double>(0.0, 0.8)};
    return source;
}

inline MirrorBehavior goldMirror() { return MirrorBehavior{materials::bulk::Au, {}}; }

/// the global transform of every object of `beamline`, by index
inline std::vector<glm::dmat4> transformsOf(const Beamline& beamline) {
    std::vector<glm::dmat4> result;
    for (const auto& object : beamline.objects) result.push_back(std::visit([](const auto& o) { return o.globalTransform; }, object));
    return result;
}

/// a path's events, all recorded events mapped to global coordinates
inline glm::dvec3 globalPosition(const Rays& rays, const std::vector<glm::dmat4>& transforms, const int i) {
    return toGlobalPoint(transforms[rays.objectId[i]], position(rays, i));
}
inline glm::dvec3 globalDirection(const Rays& rays, const std::vector<glm::dmat4>& transforms, const int i) {
    return toGlobalDir(transforms[rays.objectId[i]], direction(rays, i));
}

/// the field dotted (bilinearly, no conjugation) with a real direction
inline std::complex<double> dot(const ElectricField& e, const glm::dvec3 d) { return e[0] * d.x + e[1] * d.y + e[2] * d.z; }

}  // namespace rayx::test::invariant
