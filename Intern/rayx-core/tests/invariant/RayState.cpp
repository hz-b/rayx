#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <map>
#include <optional>

#include "invariant/InvariantHelpers.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::invariant;

namespace {

/**
 *  a beamline with one element of each kind, so that every invariant below is checked at every kind of element:
 *  source (0) -> concave gold toroid (1) -> tilted Be foil (2) -> slit (3) -> plane grating (4) -> detector (5).
 *  The toroid focuses 1 m onto 1 m at 0.05 rad grazing (R = 2 f1 f2 / ((f1 + f2) sin theta) = 20 m,
 *  rho = 2 f1 f2 sin theta / (f1 + f2) = 50 mm). The slit opening is small enough to absorb part of the beam.
 */
Beamline mixedBeamline(const int numRays) {
    const double g1 = 0.05, e1 = 2 * g1;
    const glm::dvec3 p1(0, 0, 1000);
    const glm::dvec3 p2 = p1 + 500.0 * beamDirection(e1);
    const glm::dvec3 p3 = p2 + 500.0 * beamDirection(e1);
    const glm::dvec3 p4 = p3 + 500.0 * beamDirection(e1);
    const double g4 = 0.3;
    const glm::dvec3 p5 = p4 + 1000.0 * beamDirection(e1 + 2 * g4);

    Beamline b;
    b.objects.push_back(spreadSource(numRays));
    b.objects.push_back(surface(mirrorAt(p1, g1), goldMirror(), ToroidCurvature{20000.0, 50.0, ToroidType::Concave}));
    // thickness: assumed mm (1 um of Be); the invariants below hold for any thickness
    b.objects.push_back(surface(mirrorAt(p2, 1.0, e1), FoilBehavior{materials::bulk::Be, 1e-3, 0.0, {}}));
    b.objects.push_back(surface(screenAt(p3, e1), SlitBehavior{RectArea{1.0, 0.5}, std::nullopt}));
    b.objects.push_back(surface(mirrorAt(p4, g4, e1), GratingBehavior{1, 1000.0, {}}));
    b.objects.push_back(detector(screenAt(p5, e1 + 2 * g4)));
    return b;
}

constexpr int NUM_RAYS = 20000;

}  // namespace

class Invariant_RayState : public testing::TestWithParam<DeviceType> {};

/**
 *  Every recorded direction is a unit vector. A direction is a unit vector by definition, and the rotations between
 *  frames preserve length. 1e-12: a handful of double operations on numbers of order 1.
 */
TEST_P(Invariant_RayState, DirectionsAreUnitVectors) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    ASSERT_GT(rays.size(), NUM_RAYS);
    for (int i = 0; i < rays.size(); ++i)
        ASSERT_NEAR(glm::length(direction(rays, i)), 1.0, 1e-12)
            << "event " << i << " (" << rays.eventType[i] << " at object " << rays.objectId[i] << ", path event " << rays.pathEventId[i] << ")";
}

/**
 *  The electric field of a ray is transverse: E . k = 0, for its real and imaginary part alike. In vacuum a plane
 *  wave has no longitudinal field, and reflection, transmission and diffraction produce transverse waves again.
 *  Tolerance 1e-12 |E|: round-off of the frame rotations.
 */
TEST_P(Invariant_RayState, FieldsArePerpendicularToDirection) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    ASSERT_GT(rays.size(), NUM_RAYS);
    // the worst |E . k| / |E| per object, so that a failure names every element that breaks the law
    std::map<int, double> worst;
    for (int i = 0; i < rays.size(); ++i) {
        const auto e     = field(rays, i);
        const double mag = std::sqrt(intensity(e));
        if (mag == 0) continue;
        worst[rays.objectId[i]] = std::max(worst[rays.objectId[i]], std::abs(dot(e, direction(rays, i))) / mag);
    }
    const char* names[] = {"source", "toroid mirror", "foil", "slit", "grating", "detector"};
    for (const auto& [objectId, w] : worst) EXPECT_LE(w, 1e-12) << "worst |E . k| / |E| at object " << objectId << " (" << names[objectId] << ")";
}

/**
 *  No NaN or infinity in any recorded number: every ray of this beamline either hits an element at a finite point or
 *  is absorbed, so every recorded quantity is a finite real.
 */
TEST_P(Invariant_RayState, AllValuesFinite) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    ASSERT_GT(rays.size(), NUM_RAYS);
    auto finite = [](const std::complex<double> c) { return std::isfinite(c.real()) && std::isfinite(c.imag()); };
    for (int i = 0; i < rays.size(); ++i) {
        ASSERT_TRUE(std::isfinite(rays.positionX[i]) && std::isfinite(rays.positionY[i]) && std::isfinite(rays.positionZ[i])) << i;
        ASSERT_TRUE(std::isfinite(rays.directionX[i]) && std::isfinite(rays.directionY[i]) && std::isfinite(rays.directionZ[i])) << i;
        ASSERT_TRUE(finite(rays.electricFieldX[i]) && finite(rays.electricFieldY[i]) && finite(rays.electricFieldZ[i])) << i;
        ASSERT_TRUE(std::isfinite(rays.opticalPathLength[i])) << i;
        ASSERT_TRUE(std::isfinite(rays.energy[i])) << i;
    }
}

INSTANTIATE_TEST_SUITE_P(, Invariant_RayState, testing::ValuesIn(backends()), backendName);

class Invariant_Events : public testing::TestWithParam<DeviceType> {};

/**
 *  path_event_id counts 0, 1, 2, ... along each path without gaps or repeats, and event 0 is the emission at the
 *  source, object 0, of type Emitted; no later event is an emission. This is the documented meaning of the event
 *  record in sequential tracing.
 */
TEST_P(Invariant_Events, PathEventIdsCountFromZeroStartingWithEmission) {
    const auto rays  = trace(mixedBeamline(NUM_RAYS), GetParam());
    const auto paths = groupPaths(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), NUM_RAYS) << "one path per emitted ray";
    for (const auto& [id, events] : paths) {
        for (int k = 0; k < static_cast<int>(events.size()); ++k) ASSERT_EQ(rays.pathEventId[events[k]], k) << "path " << id;
        const int first = events.front();
        ASSERT_EQ(rays.eventType[first], EventType::Emitted) << "path " << id;
        ASSERT_EQ(rays.objectId[first], 0) << "path " << id;
        ASSERT_EQ(rays.sourceId[first], 0) << "path " << id;
        for (size_t k = 1; k < events.size(); ++k) {
            ASSERT_NE(rays.eventType[events[k]], EventType::Emitted) << "path " << id << " event " << k;
            ASSERT_NE(rays.eventType[events[k]], EventType::Uninitialized) << "path " << id << " event " << k;
        }
    }
}

/**
 *  Sequential tracing visits the elements in the order listed, each at most once, so object ids strictly increase
 *  along a path.
 */
TEST_P(Invariant_Events, ElementsVisitedInOrderAtMostOnce) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    for (const auto& [id, events] : groupPaths(rays))
        for (size_t k = 1; k < events.size(); ++k)
            ASSERT_GT(rays.objectId[events[k]], rays.objectId[events[k - 1]]) << "path " << id << " event " << k;
}

/**
 *  An absorbed ray no longer exists: Absorbed is the last event of its path. The slit here absorbs part of the beam,
 *  so the check is not vacuous.
 */
TEST_P(Invariant_Events, NothingAfterAbsorption) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    int absorbed    = 0;
    for (const auto& [id, events] : groupPaths(rays))
        for (size_t k = 0; k < events.size(); ++k)
            if (rays.eventType[events[k]] == EventType::Absorbed) {
                ++absorbed;
                ASSERT_EQ(k + 1, events.size()) << "path " << id << " continues after being absorbed at object " << rays.objectId[events[k]];
            }
    EXPECT_GT(absorbed, 0) << "the slit should absorb some rays";
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Events, testing::ValuesIn(backends()), backendName);

class Invariant_PassiveElements : public testing::TestWithParam<DeviceType> {};

/**
 *  Photon energy is conserved along a path: mirrors, foils, slits and detectors are passive, and diffraction at a
 *  static grating is elastic, so no element of this beamline changes hbar omega. The energy is carried, never
 *  recomputed, so it must agree to the last few ulps.
 */
TEST_P(Invariant_PassiveElements, PhotonEnergyIsConserved) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    for (const auto& [id, events] : groupPaths(rays)) {
        const double e0 = rays.energy[events.front()];
        for (size_t k = 1; k < events.size(); ++k)
            ASSERT_DOUBLE_EQ(rays.energy[events[k]], e0) << "path " << id << " at object " << rays.objectId[events[k]];
    }
}

/**
 *  |E|^2 never increases along a path: no element of this beamline has a gain medium, so reflectivity, transmission
 *  and diffraction efficiency are all <= 1. |E|^2 does not depend on the frame a field is recorded in (frames differ
 *  by rotations). Tolerance 1e-12 relative: round-off.
 */
TEST_P(Invariant_PassiveElements, IntensityNeverIncreases) {
    const auto rays = trace(mixedBeamline(NUM_RAYS), GetParam());
    int strictlyLess = 0;
    for (const auto& [id, events] : groupPaths(rays))
        for (size_t k = 1; k < events.size(); ++k) {
            const double before = intensity(field(rays, events[k - 1])), after = intensity(field(rays, events[k]));
            ASSERT_LE(after, before * (1 + 1e-12)) << "path " << id << " at object " << rays.objectId[events[k]] << " ("
                                                    << rays.eventType[events[k]] << ")";
            if (rays.objectId[events[k]] == 1 && (after < before || rays.eventType[events[k]] == EventType::Absorbed)) ++strictlyLess;
        }
    // either as an attenuated field or as rays absorbed with probability 1 - R
    EXPECT_GT(strictlyLess, 0) << "a gold mirror at 100 eV reflects less than everything";
}

INSTANTIATE_TEST_SUITE_P(, Invariant_PassiveElements, testing::ValuesIn(backends()), backendName);
