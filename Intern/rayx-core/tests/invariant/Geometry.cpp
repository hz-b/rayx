#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <complex>
#include <optional>
#include <string>

#include "invariant/InvariantHelpers.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::invariant;

namespace {

constexpr int NUM_RAYS = 5000;

/// 1e-12: unit vectors after a few rotations and a reflection, double round-off on numbers of order 1
constexpr double DIR_TOL = 1e-12;
/// 1e-9 mm: double round-off on positions at metre distances (eps * 1e3 mm ~ 2e-13 mm, with ample margin)
constexpr double FLAT_POS_TOL = 1e-9;
/**
 *  1 nm for curved surfaces: an intersection with a quadric of radius ~1e4 mm involves cancellation in the quadratic
 *  (or an iterative solve for a toroid), which costs a few orders of magnitude over plain round-off, but a miss of
 *  more than a nanometre is a real error in the hit point, not round-off.
 */
constexpr double CURVED_POS_TOL = 1e-6;

/// the emitted ray of a path as a global line: origin and direction
struct GlobalRay {
    glm::dvec3 origin, direction;
};

GlobalRay emitted(const Rays& rays, const std::vector<glm::dmat4>& transforms, const std::vector<int>& events) {
    const int e0 = events.front();
    return {globalPosition(rays, transforms, e0), globalDirection(rays, transforms, e0)};
}

/// the event of `events` recorded at object `objectId`, or -1
int eventAt(const Rays& rays, const std::vector<int>& events, const int objectId) {
    for (const int e : events)
        if (rays.objectId[e] == objectId) return e;
    return -1;
}

/// where a global ray meets the local plane y = 0 of an element, in that element's frame; nullopt if it never does
std::optional<glm::dvec3> hitOnLocalPlane(const GlobalRay& ray, const glm::dmat4& element) {
    const auto o = toLocalPoint(element, ray.origin);
    const auto d = toLocalDir(element, ray.direction);
    if (d.y == 0) return std::nullopt;
    const double t = -o.y / d.y;
    if (t <= 0) return std::nullopt;
    return o + t * d;
}

}  // namespace

// ---- reflection ----

class Invariant_Mirror : public testing::TestWithParam<DeviceType> {};

/**
 *  Law of reflection on a flat mirror, for several grazing angles and rolls of the mirror about the beam axis: in the
 *  mirror frame the surface normal is n = (0, 1, 0), so the outgoing direction is out = in - 2 (in . n) n. The incident
 *  direction follows from the recorded emission direction and the mirror's transform (the source sits at the origin
 *  with the identity transform, so its frame is the global one). Also, every hit lies on the plane y = 0.
 *  Assumption: the direction recorded at a mirror event is the outgoing one.
 */
TEST_P(Invariant_Mirror, LawOfReflectionOnFlatMirror) {
    struct Geometry {
        double grazing, roll;
    };
    for (const auto g : {Geometry{0.01, 0.0}, Geometry{0.05, 0.4}, Geometry{0.3, -1.0}, Geometry{1.2, 2.5}}) {
        SCOPED_TRACE("grazing " + std::to_string(g.grazing) + ", roll " + std::to_string(g.roll));
        Beamline b;
        b.objects.push_back(spreadSource(NUM_RAYS));
        b.objects.push_back(surface(rigidMotion({0, 0, 1}, g.roll, {0, 0, 0}) * mirrorAt({0, 0, 1000}, g.grazing), goldMirror()));
        const auto transforms = transformsOf(b);
        const auto rays       = trace(b, GetParam());

        int hits = 0;
        for (const auto& [id, events] : groupPaths(rays)) {
            const int e = eventAt(rays, events, 1);
            if (e < 0 || rays.eventType[e] != EventType::HitElement) continue;
            ++hits;
            const auto in       = toLocalDir(transforms[1], emitted(rays, transforms, events).direction);
            const auto expected = reflect(in, {0, 1, 0});
            const auto out      = direction(rays, e);
            ASSERT_LT(in.y, 0.0) << "the beam arrives from above the surface";
            ASSERT_NEAR(out.x, expected.x, DIR_TOL) << "path " << id;
            ASSERT_NEAR(out.y, expected.y, DIR_TOL) << "path " << id;
            ASSERT_NEAR(out.z, expected.z, DIR_TOL) << "path " << id;
            ASSERT_NEAR(rays.positionY[e], 0.0, FLAT_POS_TOL) << "path " << id << ": a flat surface is the plane y = 0";
        }
        EXPECT_GT(hits, NUM_RAYS / 2) << "an unlimited mirror in the beam should be hit";
    }
}

namespace {

/// traces a single curved gold mirror at 0.05 rad grazing, 1 m from the source
struct CurvedRun {
    Rays rays;
    std::vector<glm::dmat4> transforms;
};

CurvedRun traceCurved(const Curvature& curvature, const DeviceType device) {
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), 0.01));
    b.objects.push_back(surface(mirrorAt({0, 0, 1000}, 0.05), goldMirror(), curvature));
    return {trace(b, device), transformsOf(b)};
}

}  // namespace

/**
 *  Hits on a sphere lie on the sphere, and reflect by the law of reflection about the local normal.
 *  Assumption: a sphere of radius R > 0 touches the local xz plane at the origin with normal +y and is concave, i.e.
 *  its centre is at (0, R, 0) on the side the beam arrives from (the usual convention for a focusing mirror). Then
 *  |p - c| = R at every hit, and the normal there is (c - p) / R.
 */
TEST_P(Invariant_Mirror, SphereHitsLieOnSurfaceAndReflect) {
    const double R  = 5000.0;
    const auto run  = traceCurved(SphereCurvature{R}, GetParam());
    const auto& rays = run.rays;
    const glm::dvec3 centre(0, R, 0);
    int hits = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        const int e = eventAt(rays, events, 1);
        if (e < 0 || rays.eventType[e] != EventType::HitElement) continue;
        ++hits;
        const auto p = position(rays, e);
        ASSERT_NEAR(glm::length(p - centre), R, CURVED_POS_TOL) << "path " << id << " hit at " << p.x << " " << p.y << " " << p.z;
        const auto n        = (centre - p) / R;
        const auto in       = toLocalDir(run.transforms[1], emitted(rays, run.transforms, events).direction);
        const auto expected = reflect(in, n);
        const auto out      = direction(rays, e);
        ASSERT_NEAR(glm::length(out - expected), 0.0, 1e-9) << "path " << id;
    }
    EXPECT_GT(hits, NUM_RAYS / 2);
}

/**
 *  Hits on a concave toroid lie on the torus, and reflect about its normal.
 *  Assumption: the toroid touches the local xz plane at the origin with normal +y; the long radius R is the radius of
 *  the meridional section (the yz plane, along the beam), the short radius rho that of the sagittal section (the xy
 *  plane), both centres on +y for Concave. That is the torus (r - (R - rho))^2 + x^2 = rho^2 with
 *  r = sqrt((y - R)^2 + z^2); sqrt((r - (R - rho))^2 + x^2) - rho is the signed distance to it.
 */
TEST_P(Invariant_Mirror, ToroidHitsLieOnSurfaceAndReflect) {
    const double R = 20000.0, rho = 50.0, a = R - rho;
    const auto run   = traceCurved(ToroidCurvature{R, rho, ToroidType::Concave}, GetParam());
    const auto& rays = run.rays;
    int hits         = 0;
    // the worst miss over all hits, so that a failure shows how far off the surface the hits are, not just the first
    double worstDistance = 0;
    glm::dvec3 worstHit(0);
    for (const auto& [id, events] : groupPaths(rays)) {
        const int e = eventAt(rays, events, 1);
        if (e < 0 || rays.eventType[e] != EventType::HitElement) continue;
        ++hits;
        const auto p   = position(rays, e);
        const double r = std::sqrt((p.y - R) * (p.y - R) + p.z * p.z);
        const double distance = std::sqrt((r - a) * (r - a) + p.x * p.x) - rho;
        if (std::abs(distance) > std::abs(worstDistance)) worstDistance = distance, worstHit = p;

        // the gradient of (r - a)^2 + x^2 - rho^2, up to a factor 2
        const glm::dvec3 grad(p.x, (r - a) * (p.y - R) / r, (r - a) * p.z / r);
        const auto n        = glm::normalize(grad);
        const auto in       = toLocalDir(run.transforms[1], emitted(rays, run.transforms, events).direction);
        const auto expected = reflect(in, n);
        ASSERT_NEAR(glm::length(direction(rays, e) - expected), 0.0, 1e-9) << "path " << id;
    }
    EXPECT_NEAR(worstDistance, 0.0, CURVED_POS_TOL) << "worst hit at " << worstHit.x << " " << worstHit.y << " " << worstHit.z;
    EXPECT_GT(hits, NUM_RAYS / 2);
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Mirror, testing::ValuesIn(backends()), backendName);

// ---- areas ----

class Invariant_Area : public testing::TestWithParam<DeviceType> {};

namespace {

/**
 *  traces a wide beam onto a flat mirror of limited `area` (0.05 rad grazing, 1 m away) and a detector behind it, and
 *  checks every ray against straight-line geometry: if its line meets the mirror plane inside the area (`inside`),
 *  the ray hits the mirror there; otherwise it records no hit at the mirror, and if it is traced on at all, it reaches
 *  the detector undeflected.
 */
template <typename Inside>
void checkArea(const Area& area, Inside inside, const DeviceType device) {
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), 0.04));
    b.objects.push_back(surface(mirrorAt({0, 0, 1000}, 0.05), goldMirror(), FlatCurvature{}, area));
    b.objects.push_back(detector(screenAt({0, 0, 3000})));
    const auto transforms = transformsOf(b);
    const auto rays       = trace(b, device);

    int hitCount = 0, missCount = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        const auto ray      = emitted(rays, transforms, events);
        const auto expected = hitOnLocalPlane(ray, transforms[1]);
        const int e         = eventAt(rays, events, 1);
        if (expected && inside(*expected)) {
            ++hitCount;
            ASSERT_GE(e, 0) << "path " << id << " should hit the mirror at " << expected->x << " " << expected->z;
            ASSERT_NEAR(glm::length(position(rays, e) - *expected), 0.0, FLAT_POS_TOL) << "path " << id;
        } else {
            ++missCount;
            if (e >= 0) {
                const auto p = position(rays, e);
                ASSERT_NE(rays.eventType[e], EventType::HitElement)
                    << "path " << id << " recorded a hit outside the area at x = " << p.x << ", z = " << p.z;
            }
            // whether a ray that misses an element is still traced on is up to the sequential mode; if it is, it must
            // not have been deflected by the element it missed
            const int d = eventAt(rays, events, 2);
            if (d >= 0) {
                ASSERT_NEAR(glm::length(globalDirection(rays, transforms, d) - ray.direction), 0.0, DIR_TOL) << "path " << id;
            }
        }
    }
    EXPECT_GT(hitCount, NUM_RAYS / 20) << "the beam should partly hit the area";
    EXPECT_GT(missCount, NUM_RAYS / 10) << "the beam should partly miss the area";
}

}  // namespace

/**
 *  A mirror with a RectArea is hit exactly by the rays whose straight line meets its plane inside the rectangle.
 *  Assumption: the rectangle is centred on the local origin, width along local x, height along local z (the
 *  in-plane axis along the beam), in mm.
 */
TEST_P(Invariant_Area, RectAreaBoundsHits) {
    const double w = 20.0, h = 100.0;
    checkArea(RectArea{w, h}, [&](const glm::dvec3 p) { return std::abs(p.x) <= w / 2 && std::abs(p.z) <= h / 2; }, GetParam());
}

/**
 *  A mirror with an EllipseArea is hit exactly by the rays whose straight line meets its plane inside the ellipse.
 *  Assumption: centred on the local origin, horizontal diameter along local x, vertical diameter along local z.
 */
TEST_P(Invariant_Area, EllipseAreaBoundsHits) {
    const double dx = 20.0, dz = 100.0;
    checkArea(
        EllipseArea{dx, dz},
        [&](const glm::dvec3 p) {
            const double u = p.x / (dx / 2), v = p.z / (dz / 2);
            return u * u + v * v <= 1.0;
        },
        GetParam());
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Area, testing::ValuesIn(backends()), backendName);

// ---- elements a beam passes through ----

class Invariant_Transmission : public testing::TestWithParam<DeviceType> {};

namespace {

/// traces source -> `element` (a screen 1 m downstream) -> detector at 2 m
struct ThroughRun {
    Rays rays;
    std::vector<glm::dmat4> transforms;
};

ThroughRun traceThrough(const glm::dmat4& elementTransform, const Behavior& behavior, const double angleWidth, const DeviceType device) {
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), angleWidth));
    b.objects.push_back(surface(elementTransform, behavior));
    b.objects.push_back(detector(screenAt({0, 0, 2000})));
    return {trace(b, device), transformsOf(b)};
}

/// a rectangular opening centred on the local origin, width along local x, height along local z
bool insideRect(const glm::dvec3 p, const double w, const double h) { return std::abs(p.x) <= w / 2 && std::abs(p.z) <= h / 2; }

}  // namespace

/**
 *  An aperture passes the rays inside its opening undeflected and stops the others. Geometric optics: an aperture
 *  only removes rays, it has no optical power.
 *  Assumption: apertureArea is the opening (the element's own area, unlimited here, is the plate around it), centred
 *  on the local origin, width along local x (horizontal), height along local z (vertical on a screen).
 */
TEST_P(Invariant_Transmission, ApertureStopsOutsideAndDoesNotDeflect) {
    const double w = 4.0, h = 2.0;
    const auto run   = traceThrough(screenAt({0, 0, 1000}), ApertureBehavior{RectArea{w, h}}, 0.01, GetParam());
    const auto& rays = run.rays;
    int passed = 0, stopped = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        const auto ray      = emitted(rays, run.transforms, events);
        const auto expected = hitOnLocalPlane(ray, run.transforms[1]);
        ASSERT_TRUE(expected.has_value());
        const int d = eventAt(rays, events, 2);
        if (insideRect(*expected, w, h)) {
            ++passed;
            ASSERT_GE(d, 0) << "path " << id << " passes the opening and must reach the detector";
            ASSERT_NEAR(glm::length(globalDirection(rays, run.transforms, d) - ray.direction), 0.0, DIR_TOL) << "path " << id;
        } else {
            ++stopped;
            ASSERT_LT(d, 0) << "path " << id << " hits the aperture plate at x = " << expected->x << ", z = " << expected->z
                            << " and must not continue";
        }
    }
    EXPECT_GT(passed, NUM_RAYS / 10);
    EXPECT_GT(stopped, NUM_RAYS / 10);
}

/**
 *  A slit stops every ray outside its opening, and every ray inside it continues (diffracted, so its direction is not
 *  checked). Assumption as for the aperture: slitArea is the opening, centred, width along x, height along z.
 */
TEST_P(Invariant_Transmission, SlitStopsOutsideOpening) {
    const double w = 4.0, h = 2.0;
    const auto run   = traceThrough(screenAt({0, 0, 1000}), SlitBehavior{RectArea{w, h}, std::nullopt}, 0.01, GetParam());
    const auto& rays = run.rays;
    int passed = 0, stopped = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        const auto expected = hitOnLocalPlane(emitted(rays, run.transforms, events), run.transforms[1]);
        ASSERT_TRUE(expected.has_value());
        const int d = eventAt(rays, events, 2);
        if (insideRect(*expected, w, h)) {
            ++passed;
            ASSERT_GE(d, 0) << "path " << id << " passes the opening and must reach the detector";
        } else {
            ++stopped;
            ASSERT_LT(d, 0) << "path " << id << " hits the slit blade at x = " << expected->x << ", z = " << expected->z;
        }
    }
    EXPECT_GT(passed, NUM_RAYS / 10);
    EXPECT_GT(stopped, NUM_RAYS / 10);
}

/**
 *  A foil is a plane-parallel plate with vacuum on both sides, so by Snell's law at both faces a transmitted ray
 *  leaves in the direction it arrived in, also at oblique incidence (here 0.5 rad grazing).
 *  Assumption: the direction recorded at the foil is the one the ray leaves with.
 */
TEST_P(Invariant_Transmission, FoilDoesNotDeflect) {
    const auto run   = traceThrough(mirrorAt({0, 0, 1000}, 0.5), FoilBehavior{materials::bulk::Be, 1e-3, 0.0, {}}, 0.01, GetParam());
    const auto& rays = run.rays;
    int transmitted  = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        const auto ray = emitted(rays, run.transforms, events);
        for (const int objectId : {1, 2}) {
            const int e = eventAt(rays, events, objectId);
            if (e < 0 || rays.eventType[e] != EventType::HitElement) continue;
            if (objectId == 2) ++transmitted;
            ASSERT_NEAR(glm::length(globalDirection(rays, run.transforms, e) - ray.direction), 0.0, DIR_TOL)
                << "path " << id << " at object " << objectId;
        }
    }
    EXPECT_GT(transmitted, 0) << "a thin Be foil should transmit something";
}

namespace {

/// source -> perpendicular detector at 0.5 m -> tilted detector at 1.5 m
Beamline twoDetectors() {
    Beamline b;
    b.objects.push_back(spreadSource(NUM_RAYS, glm::dmat4(1.0), 0.01));
    b.objects.push_back(detector(screenAt({0, 0, 500})));
    b.objects.push_back(detector(mirrorAt({0, 0, 1500}, 0.7)));
    return b;
}

using ComplexVec = std::array<std::complex<double>, 3>;

/// a recorded field, rotated into the global frame
ComplexVec globalField(const Rays& rays, const std::vector<glm::dmat4>& transforms, const int i) {
    const auto e  = field(rays, i);
    const auto& m = transforms[rays.objectId[i]];
    const auto re = toGlobalDir(m, {e[0].real(), e[1].real(), e[2].real()});
    const auto im = toGlobalDir(m, {e[0].imag(), e[1].imag(), e[2].imag()});
    return {std::complex<double>(re.x, im.x), std::complex<double>(re.y, im.y), std::complex<double>(re.z, im.z)};
}

/// <a, b> with a conjugated
std::complex<double> inner(const ComplexVec& a, const ComplexVec& b) {
    return std::conj(a[0]) * b[0] + std::conj(a[1]) * b[1] + std::conj(a[2]) * b[2];
}

}  // namespace

/**
 *  A detector only records: passing two detectors, one perpendicular to the beam and one tilted, leaves the direction
 *  unchanged, keeps the hit on the straight line from the source, and leaves the polarization state and intensity
 *  unchanged -- the global field is the emitted one times a common unit-modulus factor (free propagation only adds a
 *  phase, see FieldPhaseFollowsOpticalPath). Tolerances: round-off, 1e-12 on unit-size quantities, 1e-9 mm on positions.
 */
TEST_P(Invariant_Transmission, DetectorsDoNotChangeRays) {
    const auto b          = twoDetectors();
    const auto transforms = transformsOf(b);
    const auto rays       = trace(b, GetParam());

    int complete = 0;
    for (const auto& [id, events] : groupPaths(rays)) {
        ASSERT_EQ(events.size(), 3u) << "path " << id << ": unlimited detectors across the beam are always hit";
        ++complete;
        const auto ray = emitted(rays, transforms, events);
        const auto e0  = globalField(rays, transforms, events[0]);
        for (size_t k = 1; k < events.size(); ++k) {
            const int e = events[k];
            ASSERT_NEAR(glm::length(globalDirection(rays, transforms, e) - ray.direction), 0.0, DIR_TOL) << "path " << id;
            const auto ek = globalField(rays, transforms, e);
            const auto c  = inner(e0, ek) / inner(e0, e0).real();
            ASSERT_NEAR(std::abs(c), 1.0, 1e-12) << "path " << id << ": the intensity is unchanged";
            for (int j = 0; j < 3; ++j) ASSERT_NEAR(std::abs(ek[j] - c * e0[j]), 0.0, 1e-12) << "path " << id << ": the polarization is unchanged";
            // distance of the hit from the emitted line
            const auto v = globalPosition(rays, transforms, e) - ray.origin;
            ASSERT_NEAR(glm::length(v - glm::dot(v, ray.direction) * ray.direction), 0.0, FLAT_POS_TOL) << "path " << id;
            ASSERT_GT(glm::dot(v, ray.direction), 0.0) << "path " << id << ": rays travel forward";
        }
    }
    EXPECT_EQ(complete, NUM_RAYS);
}

/**
 *  In free space a ray's field advances in phase by k L over an optical path L, k = 2 pi / lambda: between two
 *  detector events the global field is multiplied by exp(s i k dL), dL the growth of the optical path length, with one
 *  sign s (the e^{+ikL} / e^{-ikL} convention) for all rays. lambda[mm] = 1239.841984332e-6 / E[eV].
 *  Tolerance 1e-4 rad: k dL is ~1e8 rad here, so double round-off of the path length (~1e-12 mm) costs ~1e-6 rad;
 *  1e-4 rad is lambda / 60000, still far below any random phase.
 */
TEST_P(Invariant_Transmission, FieldPhaseFollowsOpticalPath) {
    const auto b          = twoDetectors();
    const auto transforms = transformsOf(b);
    const auto rays       = trace(b, GetParam());

    double sign = 0;
    for (const auto& [id, events] : groupPaths(rays))
        for (size_t k = 1; k < events.size(); ++k) {
            const int a = events[k - 1], e = events[k];
            const auto ea = globalField(rays, transforms, a), ek = globalField(rays, transforms, e);
            const double phase  = std::arg(inner(ea, ek));
            const double lambda = 1239.841984332e-6 / rays.energy[a];
            const double kdl    = 2 * PI / lambda * (rays.opticalPathLength[e] - rays.opticalPathLength[a]);
            const double plus = std::remainder(phase - kdl, 2 * PI), minus = std::remainder(phase + kdl, 2 * PI);
            if (sign == 0) sign = std::abs(plus) < std::abs(minus) ? 1 : -1;
            ASSERT_NEAR(sign > 0 ? plus : minus, 0.0, 1e-4)
                << "path " << id << " to object " << rays.objectId[e] << ": phase " << phase << ", k dL " << kdl << ", convention "
                << (sign > 0 ? "e^{+ikL}" : "e^{-ikL}") << " (other sign leaves " << (sign > 0 ? minus : plus) << ")";
        }
}

// ---- sources ----

/**
 *  A source's globalTransform places it like any object: a ray emitted from the local origin along local +z starts at
 *  M (0, 0, 0) and travels along M (0, 0, 1). So the hit on a detector across the beam, at the global z = 1000 mm plane,
 *  is where that global line meets the plane, and the optical path length there is the length of the line segment.
 *  Several placements: translations along each axis and a rotation.
 */
TEST_P(Invariant_Transmission, SourceFollowsItsGlobalTransform) {
    struct Placement {
        const char* name;
        glm::dmat4 m;
    };
    const Placement placements[] = {
        {"shifted up", rigidMotion({0, 0, 1}, 0.0, {0, 10, 0})},
        {"shifted sideways and back", rigidMotion({0, 0, 1}, 0.0, {5, 0, -100})},
        {"tilted up", placeRotatedAboutX({0, 0, 0}, -0.02)},
        {"rotated and shifted", rigidMotion({1, 1, 0}, 0.03, {2, -3, 50})},
    };
    for (const auto& placement : placements) {
        SCOPED_TRACE(placement.name);
        Beamline b;
        auto source            = pointSource(1);
        source.globalTransform = placement.m;
        b.objects.push_back(source);
        b.objects.push_back(detector(screenAt({0, 0, 1000})));
        const auto transforms = transformsOf(b);
        const auto rays       = trace(b, GetParam());

        const auto origin = toGlobalPoint(placement.m, {0, 0, 0});
        const auto dir    = toGlobalDir(placement.m, {0, 0, 1});
        const double t    = (1000.0 - origin.z) / dir.z;
        const auto hit    = origin + t * dir;

        const auto paths = groupPaths(rays);
        ASSERT_EQ(paths.size(), 1u);
        const auto& events = paths.begin()->second;
        ASSERT_EQ(events.size(), 2u);
        const auto p = globalPosition(rays, transforms, events[1]);
        EXPECT_NEAR(p.x, hit.x, FLAT_POS_TOL);
        EXPECT_NEAR(p.y, hit.y, FLAT_POS_TOL);
        EXPECT_NEAR(p.z, hit.z, FLAT_POS_TOL);
        EXPECT_NEAR(rays.opticalPathLength[events[1]] - rays.opticalPathLength[events[0]], t, FLAT_POS_TOL);
    }
}

INSTANTIATE_TEST_SUITE_P(, Invariant_Transmission, testing::ValuesIn(backends()), backendName);
