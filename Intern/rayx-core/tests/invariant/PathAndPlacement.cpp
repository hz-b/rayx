#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>
#include <utility>

#include "invariant/InvariantHelpers.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::invariant;

namespace {

constexpr int NUM_RAYS = 5000;

}  // namespace

// ---- optical path length ----

class Invariant_OpticalPath : public testing::TestWithParam<DeviceType> {};

/**
 *  Between two consecutive events, the optical path length grows by exactly the geometric distance travelled, since
 *  the ray crosses vacuum (n = 1) in a straight line. Positions are mapped to global coordinates with the transforms
 *  the beamline was built with. Two flat mirrors and a detector, so every segment is a straight line in vacuum.
 *  Tolerance 1e-9 mm: double round-off over metre distances.
 *  Assumption: the optical path length is in mm, like positions.
 */
TEST_P(Invariant_OpticalPath, GrowsByDistanceTravelled) {
    const double g = 0.05;
    const glm::dvec3 p1(0, 0, 1000);
    const glm::dvec3 p2 = p1 + 800.0 * beamDirection(2 * g);
    const glm::dvec3 p3 = p2 + 1200.0 * beamDirection(4 * g);
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), 0.004));
    b.objects.push_back(surface(mirrorAt(p1, g), goldMirror()));
    b.objects.push_back(surface(mirrorAt(p2, g, 2 * g), goldMirror()));
    b.objects.push_back(detector(screenAt(p3, 4 * g)));
    const auto transforms = transformsOf(b);
    const auto rays       = trace(b, GetParam());

    int segments = 0;
    for (const auto& [id, events] : groupPaths(rays))
        for (size_t k = 1; k < events.size(); ++k) {
            const int a = events[k - 1], c = events[k];
            const double distance = glm::length(globalPosition(rays, transforms, c) - globalPosition(rays, transforms, a));
            const double grown    = rays.opticalPathLength[c] - rays.opticalPathLength[a];
            ASSERT_NEAR(grown, distance, 1e-9) << "path " << id << " from object " << rays.objectId[a] << " to " << rays.objectId[c];
            ++segments;
        }
    EXPECT_GT(segments, 2 * NUM_RAYS);
}

INSTANTIATE_TEST_SUITE_P(, Invariant_OpticalPath, testing::ValuesIn(backends()), backendName);

// ---- placement ----

namespace {

/// source -> flat gold mirror -> concave gold sphere -> plane grating -> detector
Beamline placementBeamline() {
    const double g1 = 0.05, g2 = 0.04, g3 = 0.2;
    const glm::dvec3 p1(0, 0, 1000);
    const glm::dvec3 p2 = p1 + 1000.0 * beamDirection(2 * g1);
    const glm::dvec3 p3 = p2 + 1000.0 * beamDirection(2 * g1 + 2 * g2);
    const glm::dvec3 p4 = p3 + 1000.0 * beamDirection(2 * g1 + 2 * g2 + 2 * g3);
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS));
    b.objects.push_back(surface(mirrorAt(p1, g1), goldMirror()));
    b.objects.push_back(surface(mirrorAt(p2, g2, 2 * g1), goldMirror(), SphereCurvature{20000.0}));
    b.objects.push_back(surface(mirrorAt(p3, g3, 2 * g1 + 2 * g2), GratingBehavior{1, 600.0, {}}));
    b.objects.push_back(detector(screenAt(p4, 2 * g1 + 2 * g2 + 2 * g3)));
    return b;
}

/// the beamline with every object moved by the rigid motion `motion`
Beamline moved(Beamline b, const glm::dmat4& motion) {
    for (auto& object : b.objects) std::visit([&](auto& o) { o.globalTransform = motion * o.globalTransform; }, object);
    return b;
}

}  // namespace

class Invariant_Placement : public testing::TestWithParam<DeviceType> {};

/**
 *  Physics does not depend on where the laboratory is or how it is oriented: moving the whole beamline (source and
 *  every element) by one rigid motion leaves every event, recorded in its object's own frame, unchanged -- position,
 *  direction, field, optical path length, energy, event type. Same seed, so the same random draws.
 *  Tolerances: 1e-9 mm for positions and path lengths, 1e-12 for directions and fields, round-off of the extra
 *  rotation at metre scales.
 */
TEST_P(Invariant_Placement, RigidMotionKeepsLocalResults) {
    struct Motion {
        const char* name;
        glm::dmat4 m;
    };
    const Motion motions[] = {
        {"translation", rigidMotion({0, 0, 1}, 0.0, {123.4, -56.7, 890.1})},
        {"rotation about the beam axis", rigidMotion({0, 0, 1}, 0.7, {0, 0, 0})},
        {"general rotation and translation", rigidMotion({1, 2, 3}, 1.1, {-300, 40, 2500})},
    };

    const auto base      = placementBeamline();
    const auto baseRays  = trace(base, GetParam());
    const auto basePaths = groupPaths(baseRays);
    ASSERT_EQ(static_cast<int>(basePaths.size()), NUM_RAYS);

    for (const auto& motion : motions) {
        SCOPED_TRACE(motion.name);
        const auto rays  = trace(moved(base, motion.m), GetParam());
        const auto paths = groupPaths(rays);
        ASSERT_EQ(paths.size(), basePaths.size());
        for (const auto& [id, baseEvents] : basePaths) {
            const auto it = paths.find(id);
            ASSERT_NE(it, paths.end()) << "path " << id << " is missing";
            const auto& events = it->second;
            ASSERT_EQ(events.size(), baseEvents.size()) << "path " << id;
            for (size_t k = 0; k < events.size(); ++k) {
                const int a = baseEvents[k], c = events[k];
                ASSERT_EQ(rays.objectId[c], baseRays.objectId[a]) << "path " << id << " event " << k;
                ASSERT_EQ(rays.eventType[c], baseRays.eventType[a]) << "path " << id << " event " << k;
                ASSERT_NEAR(glm::length(position(rays, c) - position(baseRays, a)), 0.0, 1e-9) << "path " << id << " event " << k;
                ASSERT_NEAR(glm::length(direction(rays, c) - direction(baseRays, a)), 0.0, 1e-12) << "path " << id << " event " << k;
                // the field's phase advances by 2 pi OPL / lambda, so it inherits the round-off of the optical path
                // amplified by 2 pi / lambda (5e5 per mm at 100 eV). A double at 3 m has an ulp of 4.5e-13 mm, and a
                // path runs through a few transforms and segments: allowing 20 ulp of path gives 9e-12 mm, i.e.
                // 4.6e-6 rad of phase, hence 1e-5 for a unit amplitude field.
                const auto e = field(rays, c), e0 = field(baseRays, a);
                for (int j = 0; j < 3; ++j) ASSERT_NEAR(std::abs(e[j] - e0[j]), 0.0, 1e-5) << "path " << id << " event " << k;
                ASSERT_NEAR(rays.opticalPathLength[c], baseRays.opticalPathLength[a], 1e-9) << "path " << id << " event " << k;
                ASSERT_EQ(rays.energy[c], baseRays.energy[a]) << "path " << id << " event " << k;
            }
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Placement, testing::ValuesIn(backends()), backendName);

// ---- grating ----

class Invariant_Grating : public testing::TestWithParam<DeviceType> {};

/**
 *  The grating equation in its vector form, which needs no sign convention for angles: with the grooves along local
 *  x, the grating vector points along local z, so diffraction into order m conserves the x component of the
 *  direction and changes its z component by m N lambda,
 *      out_x = in_x,   out_z - in_z = +-(m N lambda)   (sin alpha + sin beta = m N lambda for in-plane rays),
 *  with lambda[mm] = 1239.841984332e-6 / E[eV] (hc exact in the 2019 SI) and N in lines/mm. Order 0 is the specular reflection. The sign of the
 *  shift is a convention, but it must be the same for all rays of one order and flip with the sign of m.
 *  Also: the diffracted ray leaves above the surface (out_y > 0) as a unit vector.
 *  Assumptions: grooves run along local x (line density counted along local z), lineDensity in lines/mm.
 */
TEST_P(Invariant_Grating, VectorGratingEquation) {
    const double energy = 100.0, N = 1000.0, grazing = 0.3;
    const double lambda = 1239.841984332e-6 / energy;  // mm, hc = 1239.841984332 eV nm (exact in the 2019 SI)
    std::map<int, double> shiftSign;

    for (const int m : {-2, -1, 0, 1, 2}) {
        SCOPED_TRACE("order " + std::to_string(m));
        Beamline b;
        b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), 0.004, energy, 0.0));
        b.objects.push_back(surface(mirrorAt({0, 0, 1000}, grazing), GratingBehavior{m, N, {}}));
        const auto transforms = transformsOf(b);
        const auto rays       = trace(b, GetParam());

        int hits = 0;
        for (const auto& [id, events] : groupPaths(rays)) {
            if (events.size() < 2 || rays.eventType[events[1]] != EventType::HitElement) continue;
            ++hits;
            const int e    = events[1];
            const auto in  = toLocalDir(transforms[1], globalDirection(rays, transforms, events[0]));
            const auto out = direction(rays, e);
            ASSERT_NEAR(rays.energy[e], energy, 1e-12 * energy);
            ASSERT_NEAR(out.x, in.x, 1e-12) << "path " << id << ": the groove direction component is conserved";
            ASSERT_NEAR(std::abs(out.z - in.z), std::abs(m) * N * lambda, 1e-12) << "path " << id;
            ASSERT_GT(out.y, 0.0) << "path " << id;
            ASSERT_NEAR(glm::length(out), 1.0, 1e-12) << "path " << id;
            if (m == 0) {
                ASSERT_NEAR(glm::length(out - reflect(in, {0, 1, 0})), 0.0, 1e-12) << "path " << id << ": order 0 is specular";
            } else {
                const double sign = (out.z - in.z) > 0 ? 1.0 : -1.0;
                if (!shiftSign.count(m)) shiftSign[m] = sign;
                ASSERT_EQ(sign, shiftSign[m]) << "path " << id << ": all rays of one order shift the same way";
            }
        }
        EXPECT_GT(hits, NUM_RAYS / 2);
    }
    ASSERT_EQ(shiftSign.size(), 4u);
    EXPECT_EQ(shiftSign[1], -shiftSign[-1]) << "orders +1 and -1 lie on opposite sides of the specular beam";
    EXPECT_EQ(shiftSign[2], -shiftSign[-2]);
    EXPECT_EQ(shiftSign[1], shiftSign[2]) << "orders of one sign lie on the same side";
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Grating, testing::ValuesIn(backends()), backendName);
