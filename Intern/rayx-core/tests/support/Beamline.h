/**
 *  @file
 *  @brief Building beamlines for tests and tracing them.
 *
 *  Geometry conventions, the ones rayx uses:
 *  - the beam travels along +z, y is up
 *  - a source emits along its local +z
 *  - an element's surface lies in its local xz plane with the normal along local +y, and a ray arriving at grazing
 *    angle theta travels along local (0, -sin theta, cos theta)
 *  - events at a source are recorded in the source's frame, events at an element in the element's frame
 *
 *  So every element here is placed by a rotation about x: `mirrorAt` tilts a surface to a grazing angle against a beam
 *  of a given elevation, `screenAt` puts a surface perpendicular to it.
 */

#pragma once

#include <cmath>
#include <complex>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "rayx/rayx.h"

namespace rayx::test {

constexpr double PI = 3.14159265358979323846;

/// a rotation by `angle` about the x axis, followed by a translation to `position`
inline glm::dmat4 placeRotatedAboutX(const glm::dvec3 position, const double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    glm::dmat4 m(1.0);
    m[1] = glm::dvec4(0, c, s, 0);   // local y
    m[2] = glm::dvec4(0, -s, c, 0);  // local z
    m[3] = glm::dvec4(position, 1);
    return m;
}

/// the direction of a beam travelling at `elevation` above +z, in the yz plane
inline glm::dvec3 beamDirection(const double elevation) { return glm::dvec3(0, std::sin(elevation), std::cos(elevation)); }

/// a surface at `position` that a beam of `elevation` hits at grazing angle `grazing`, reflecting it upwards
inline glm::dmat4 mirrorAt(const glm::dvec3 position, const double grazing, const double elevation = 0.0) {
    return placeRotatedAboutX(position, -(elevation + grazing));
}

/// a surface at `position`, perpendicular to a beam of `elevation`, facing it
inline glm::dmat4 screenAt(const glm::dvec3 position, const double elevation = 0.0) { return mirrorAt(position, PI / 2, elevation); }

inline LocalElectricField horizontalPolarization() { return {std::complex<double>(1, 0), std::complex<double>(0, 0)}; }
inline LocalElectricField verticalPolarization() { return {std::complex<double>(0, 0), std::complex<double>(1, 0)}; }

/// a point source at the origin, all its distributions fixed: origin 0, angles 0, the given energy
inline PointSource pointSource(const int numRays, const double energy = 100.0) {
    PointSource source{};
    source.globalTransform = glm::dmat4(1.0);
    source.numRays         = numRays;
    source.rayOrigin       = {0.0, 0.0, 0.0};
    source.rayAngle        = {0.0, 0.0};
    source.rayEnergy       = energy;
    source.polarization    = horizontalPolarization();
    return source;
}

inline SurfaceElement surface(const glm::dmat4& transform, Behavior behavior, Curvature curvature = FlatCurvature{}, Area area = UnlimitedArea{}) {
    SurfaceElement element{};
    element.globalTransform = transform;
    element.area            = std::move(area);
    element.curvature       = std::move(curvature);
    element.slopeError      = SlopeError{0.0, 0.0};
    element.behavior        = std::move(behavior);
    return element;
}

inline SurfaceElement detector(const glm::dmat4& transform, Area area = UnlimitedArea{}) {
    return surface(transform, DetectorBehavior{}, FlatCurvature{}, std::move(area));
}

struct TraceOptions {
    uint64_t seed = 1;
    bool sequential = true;
    std::optional<int> maxBatchSize{};
    std::optional<int> maxEvents{};          ///< non-sequential only
    RayAttrMask attrRecordMask = RayAttrMask::All;
    std::vector<bool> objectRecordMask{};  ///< empty: record every object
};

/// traces `beamline` on a device of type `device`
inline Rays trace(const Beamline& beamline, const DeviceType device, const TraceOptions& options = {}) {
    auto objectRecordMask = options.objectRecordMask;
    if (objectRecordMask.empty()) objectRecordMask.assign(beamline.objects.size(), true);

    TraceMode traceMode = TraceModeSequential{};
    if (!options.sequential) traceMode = TraceModeNonSequential{.maxEvents = options.maxEvents};

    const auto params = TraceParams{
        .seed             = options.seed,
        .traceMode        = traceMode,
        .objectRecordMask = std::move(objectRecordMask),
        .attrRecordMask   = options.attrRecordMask,
        .maxBatchSize     = options.maxBatchSize,
    };
    auto tracer = Tracer(DeviceConfig(device));
    return tracer.trace(beamline, params);
}

/// the indices of the events recorded at object `objectId`
inline std::vector<int> eventsAt(const Rays& rays, const int objectId) {
    std::vector<int> result;
    for (int i = 0; i < rays.size(); ++i)
        if (rays.objectId[i] == objectId) result.push_back(i);
    return result;
}

inline glm::dvec3 position(const Rays& rays, const int i) { return {rays.positionX[i], rays.positionY[i], rays.positionZ[i]}; }
inline glm::dvec3 direction(const Rays& rays, const int i) { return {rays.directionX[i], rays.directionY[i], rays.directionZ[i]}; }
inline ElectricField field(const Rays& rays, const int i) { return {rays.electricFieldX[i], rays.electricFieldY[i], rays.electricFieldZ[i]}; }

/// |E|^2 summed over the components
inline double intensity(const ElectricField& e) { return std::norm(e[0]) + std::norm(e[1]) + std::norm(e[2]); }

}  // namespace rayx::test
