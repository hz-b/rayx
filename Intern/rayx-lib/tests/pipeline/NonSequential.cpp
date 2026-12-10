/**
 *  @file
 *  @brief Non-sequential tracing (TraceModeNonSequential in Tracer.h), tested against its specification:
 *
 *      Each ray goes on to the nearest element ahead of it, whichever that is, until it hits none, is absorbed or
 *      reaches maxEvents: elements in any order, any of them any number of times, from either face. The order of the
 *      objects does not matter, and there may be any number of sources, anywhere among them.
 *
 *  Two kinds of tests: beamlines without anything non-sequential about them must trace exactly as in sequential mode,
 *  and small beamlines whose non-sequential paths follow from their geometry.
 */

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "pipeline/PipelineSupport.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::pipeline;

namespace {

/**
 *  Relative tolerance between two traces of the same rays that may compute the same hit by a different order of
 *  operations (non-sequential tracing has to find the nearest element first, sequential tracing knows it). A few ulp
 *  per operation over the about 100 operations of a trace through a handful of elements is below 1e-13; 1e-9 is the
 *  tolerance the backend comparison uses, still far below anything physical. Integers, event types and rng counters
 *  are compared exactly: the random draws must be the same.
 */
constexpr double MODE_TOLERANCE = 1e-9;

/// positions computed through a few intersections, within this [mm]
constexpr double POSITION_TOLERANCE = 1e-9;

Object asObject(const Source& source) {
    return std::visit([](const auto& s) -> Object { return s; }, source);
}

/// a point source with origin x uniform in [-5, 5], everything else fixed: a flat fan of parallel rays along local z
PointSource lineSource(const int numRays) {
    auto source      = pointSource(numRays);
    source.rayOrigin = {UniformDistribution{0.0, 10.0}, 0.0, 0.0};
    return source;
}

/// a lossless reflector: a grating of order 0 reflects specularly, and a grating diffracts without loss (model_api.h)
Behavior losslessMirror() { return GratingBehavior{.orderOfDiffraction = 0, .lineDensity = 0.0, .vls = {}}; }

Rays traceNonSequential(const Beamline& beamline, const DeviceType device, TraceOptions options = {}) {
    options.sequential = false;
    return trace(beamline, device, options);
}

/// expects every event of `rays` to have source_id `sourceId`
void expectSourceId(const Rays& rays, const int sourceId, const char* what) {
    ASSERT_EQ(static_cast<int>(rays.sourceId.size()), rays.size()) << what << ": source_id not recorded";
    int wrong = 0, firstWrong = -1;
    for (int i = 0; i < rays.size(); ++i)
        if (rays.sourceId[i] != sourceId && wrong++ == 0) firstWrong = i;
    EXPECT_EQ(wrong, 0) << what << ": " << wrong << " events with source_id != " << sourceId << ", e.g. path " << rays.pathId[firstWrong]
                        << " event " << rays.pathEventId[firstWrong] << " has " << rays.sourceId[firstWrong];
}

/**
 *  traces `beamline` in both modes and expects the same events; returns the sequential trace for further checks.
 *  Rays.h: source_id is the index in Beamline::objects of the source that emitted the ray, the same for every event of
 *  a path; the source of every beamline here is at index 0, so every event of either trace has source_id 0.
 */
Rays expectModesAgree(const Beamline& beamline, const DeviceType device, const uint64_t seed) {
    const auto sequential    = trace(beamline, device, {.seed = seed});
    const auto nonSequential = traceNonSequential(beamline, device, {.seed = seed});
    EXPECT_TRUE(nonSequential.isValid());
    EXPECT_EQ(firstDifference(sequential, nonSequential, MODE_TOLERANCE), "");
    expectSourceId(sequential, 0, "sequential");
    expectSourceId(nonSequential, 0, "non-sequential");
    return sequential;
}

int countType(const Rays& rays, const EventType type) {
    int n = 0;
    for (const auto t : rays.eventType) n += t == type;
    return n;
}

/**
 *  Builds a beamline along the beam: each element is placed `distance` along the current beam direction from the
 *  previous one, perpendicular to the beam or at a grazing angle, as support/Beamline.h places them.
 */
struct Chain {
    Beamline beamline;
    glm::dvec3 at{0.0};
    double elevation = 0.0;

    explicit Chain(const Source& source) { beamline.objects.push_back(asObject(source)); }

    /// a reflecting element at grazing angle `grazing`; the beam goes on 2 `grazing` higher
    Chain& reflect(const double distance, const double grazing, Behavior behavior, Curvature curvature, Area area,
                   const SlopeError slopeError = {0.0, 0.0}) {
        at += distance * beamDirection(elevation);
        auto element       = surface(mirrorAt(at, grazing, elevation), std::move(behavior), std::move(curvature), std::move(area));
        element.slopeError = slopeError;
        beamline.objects.push_back(element);
        elevation += 2 * grazing;
        return *this;
    }

    /// an element the beam passes through, tilted to `grazing` (PI / 2: perpendicular); the beam's direction is kept
    Chain& pass(const double distance, const double grazing, Behavior behavior, Area area) {
        at += distance * beamDirection(elevation);
        beamline.objects.push_back(surface(mirrorAt(at, grazing, elevation), std::move(behavior), FlatCurvature{}, std::move(area)));
        return *this;
    }

    /// an unlimited detector perpendicular to the beam
    Chain& detect(const double distance) {
        at += distance * beamDirection(elevation);
        beamline.objects.push_back(detector(screenAt(at, elevation)));
        return *this;
    }
};

// ---- the waveguide ----

/**
 *  Two lossless plane mirrors facing each other, the bottom one in the plane y = -1 facing up (object 1), the top one in
 *  y = +1 facing down (object 2), both from z = 0 to z = `length`, 10 mm wide; a detector perpendicular to z at
 *  z = `detectorZ` (object 3). The source (object 0) emits from y = 0, z = 0, x uniform in [-2, 2], downwards at slope
 *  dy/dz = -SLOPE.
 *
 *  Unfolded, the ray is a straight line of slope SLOPE crossing the planes y = +-1 at z_k = (2k - 1) / SLOPE: bounce k
 *  is on the bottom mirror for odd k and on the top one for even k, while z_k < `length`. After the last bounce the ray
 *  leaves the waveguide at the same slope (crossing the other plane again only beyond `length`, outside the mirror) and
 *  hits the detector.
 */
constexpr double SLOPE = 0.1;  ///< tan of the rays' angle psi: bounces at z = 10, 30, 50, ...

glm::dmat4 facingDown(const glm::dvec3 position) {
    glm::dmat4 m(1.0);  // a rotation by pi about z: local x = -x, local y = -y, local z = z
    m[0] = glm::dvec4(-1, 0, 0, 0);
    m[1] = glm::dvec4(0, -1, 0, 0);
    m[3] = glm::dvec4(position, 1);
    return m;
}

Beamline waveguide(const int numRays, const double length, const double detectorZ) {
    auto source      = pointSource(numRays);
    source.rayOrigin = {UniformDistribution{0.0, 4.0}, 0.0, 0.0};
    source.rayAngle  = {0.0, std::atan(SLOPE)};
    const auto area  = RectArea{10.0, length};
    const auto bottom = surface(placeRotatedAboutX({0, -1, length / 2}, 0.0), losslessMirror(), FlatCurvature{}, area);
    const auto top    = surface(facingDown({0, 1, length / 2}), losslessMirror(), FlatCurvature{}, area);
    return Beamline{{source, bottom, top, detector(screenAt({0, 0, detectorZ}))}};
}

/// the z of bounce k (from 1) in the waveguide
double bounceZ(const int k) { return (2 * k - 1) / SLOPE; }

/// the number of bounces in a waveguide of `length`
int bounces(const double length) {
    int k = 0;
    while (bounceZ(k + 1) < length) ++k;
    return k;
}

/// the height at which the ray leaving a waveguide of `length` reaches z
double heightAfter(const double length, const double z) {
    const int n = bounces(length);
    // after bounce n the ray moves away from the mirror it hit: up from the bottom one (n odd), down from the top one
    return n % 2 == 1 ? -1 + SLOPE * (z - bounceZ(n)) : 1 - SLOPE * (z - bounceZ(n));
}

/**
 *  checks event `eventId` (>= 1) of a waveguide path as bounce `eventId`: on the right mirror, at the right place in its
 *  frame, leaving it at the angle it came in with. `x0` is the ray's start x.
 */
void expectBounce(const Rays& rays, const int i, const int eventId, const double x0, const double length) {
    const bool bottom = eventId % 2 == 1;
    EXPECT_EQ(rays.objectId[i], bottom ? 1 : 2) << "bounce " << eventId;
    // the top mirror's local x is -x; both have their local z = z - length / 2
    EXPECT_NEAR(rays.positionX[i], bottom ? x0 : -x0, POSITION_TOLERANCE) << "bounce " << eventId;
    EXPECT_NEAR(rays.positionY[i], 0.0, POSITION_TOLERANCE) << "bounce " << eventId;
    EXPECT_NEAR(rays.positionZ[i], bounceZ(eventId) - length / 2, POSITION_TOLERANCE) << "bounce " << eventId;
    // leaving at grazing angle psi: local (0, sin psi, cos psi)
    const double s = SLOPE / std::sqrt(1 + SLOPE * SLOPE), c = 1 / std::sqrt(1 + SLOPE * SLOPE);
    EXPECT_NEAR(rays.directionX[i], 0.0, 1e-12) << "bounce " << eventId;
    EXPECT_NEAR(rays.directionY[i], s, 1e-12) << "bounce " << eventId;
    EXPECT_NEAR(rays.directionZ[i], c, 1e-12) << "bounce " << eventId;
}

}  // namespace

// ---- equivalence with sequential tracing ----

class Pipeline_NonSequentialEquivalence : public testing::TestWithParam<DeviceType> {};

/**
 *  The random beamline of PipelineSupport.h (source, gold mirror, detector, all unlimited) has nothing non-sequential:
 *  the beam meets the mirror's plane at z = 1000 before the detector's (which it would meet near z = 2005), is
 *  reflected upwards away from the mirror, and goes on away from everything after the detector. So each ray hits
 *  the elements in listed order, each once, or ends absorbed at the mirror, and both modes must record the same events.
 */
TEST_P(Pipeline_NonSequentialEquivalence, RandomBeamline) {
    const auto rays = expectModesAgree(randomBeamline(randomPointSource(500)), GetParam(), 21);
    EXPECT_GT(eventsAt(rays, 2).size(), 250u);
}

/**
 *  The same for a product source: every combination of values reaches the detector the same way.
 */
TEST_P(Pipeline_NonSequentialEquivalence, ProductSource) {
    const auto rays = expectModesAgree(randomBeamline(productSource(5)), GetParam(), 22);
    EXPECT_GT(eventsAt(rays, 2).size(), 30u);
}

/**
 *  A slit perpendicular to the beam at z = 500 whose blade (50 x 50 mm) holds every ray (they spread to a few mm), with
 *  a 1 x 1 mm opening: the rays outside the opening are absorbed there, the others pass, diffracted by a negligible
 *  1e-5 rad, to the detector. A ray that passes goes on forwards and cannot come back to the slit.
 */
TEST_P(Pipeline_NonSequentialEquivalence, Slit) {
    Chain chain(randomPointSource(500));
    chain.pass(500, PI / 2, SlitBehavior{RectArea{1.0, 1.0}, std::nullopt}, RectArea{50.0, 50.0}).detect(500);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 23);
    EXPECT_GT(countType(rays, EventType::Absorbed), 0) << "the opening must absorb some rays for this case to mean something";
    EXPECT_GT(eventsAt(rays, 2).size(), 0u);
}

/**
 *  A grating diffracting into order 1 at 100 lines/mm, grazing 0.1 rad (the first order leaves about 0.01 rad off the
 *  specular direction), then a detector. The grating's area (50 x 300 mm) holds the beam's footprint (about 3 mm / 0.1
 *  = 30 mm long); the diffracted beam rises away from the grating's plane, and the detector's plane, perpendicular to
 *  the specular beam 1000 mm on, is not met by the incoming beam before the grating.
 */
TEST_P(Pipeline_NonSequentialEquivalence, Grating) {
    Chain chain(randomPointSource(500));
    chain.reflect(1000, 0.1, GratingBehavior{.orderOfDiffraction = 1, .lineDensity = 100.0, .vls = {}}, FlatCurvature{}, RectArea{50.0, 300.0})
        .detect(1000);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 24);
    EXPECT_EQ(eventsAt(rays, 2).size(), 500u) << "a grating diffracts every ray without loss";
}

/**
 *  A 50 nm aluminium foil tilted to 45 degrees in the beam, then a detector. A foil transmits without changing the
 *  direction (a parallel slab), so the beam goes straight on to the detector and never meets the foil again.
 */
TEST_P(Pipeline_NonSequentialEquivalence, Foil) {
    Chain chain(randomPointSource(500));
    chain.pass(1000, PI / 4, FoilBehavior{.substrate = materials::bulk::Al, .substrateThickness = 50.0, .coating = {}}, RectArea{100.0, 100.0})
        .detect(1000);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 25);
    EXPECT_GT(eventsAt(rays, 2).size(), 0u);
}

/**
 *  A gold sphere of radius 100 m at grazing 0.05 rad, 50 x 200 mm, then a detector. A full sphere is met by a line
 *  twice; the second intersection of the reflected ray (and the first of the incoming one) lies a chord 2 R sin(theta)
 *  = 10 m away, far outside the area and beyond the detector, so the mirror is hit once, at its area.
 */
TEST_P(Pipeline_NonSequentialEquivalence, SphereMirror) {
    Chain chain(randomPointSource(500));
    chain.reflect(1000, 0.05, MirrorBehavior{materials::bulk::Au, {}}, SphereCurvature{100000.0}, RectArea{50.0, 200.0}).detect(1000);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 26);
    EXPECT_GT(eventsAt(rays, 2).size(), 250u);
}

/**
 *  A gold toroid, long radius 100 m and short radius 1 m, at grazing 0.05 rad, 50 x 200 mm, then a detector. In the
 *  meridional plane the ray passes the torus's centre at R cos(theta) = 99.9 m, outside its inner circle of radius
 *  R - 2 rho = 98 m, so the only other intersection is the outer circle's again, 2 R sin(theta) = 10 m on.
 */
TEST_P(Pipeline_NonSequentialEquivalence, ToroidMirror) {
    Chain chain(randomPointSource(500));
    chain.reflect(1000, 0.05, MirrorBehavior{materials::bulk::Au, {}}, ToroidCurvature{100000.0, 1000.0, ToroidType::Concave}, RectArea{50.0, 200.0})
        .detect(1000);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 27);
    EXPECT_GT(eventsAt(rays, 2).size(), 250u);
}

/**
 *  Two gold mirrors with slope errors (1 and 2 arcsec, so the beam's direction changes by 1e-5 rad at most), each
 *  reflecting upwards by 0.1 rad, then a detector. The slope errors are random draws per hit; both modes hit the
 *  same mirrors in the same order, so they must draw the same numbers (TraceParams::seed: the same seed gives bit
 *  identical events), and the rng counters must agree.
 */
TEST_P(Pipeline_NonSequentialEquivalence, SlopeErrors) {
    Chain chain(randomPointSource(500));
    chain.reflect(1000, 0.05, MirrorBehavior{materials::bulk::Au, {}}, FlatCurvature{}, RectArea{50.0, 300.0}, SlopeError{1.0, 2.0})
        .reflect(1000, 0.05, MirrorBehavior{materials::bulk::Au, {}}, FlatCurvature{}, RectArea{50.0, 300.0}, SlopeError{2.0, 1.0})
        .detect(1000);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 28);
    EXPECT_GT(eventsAt(rays, 3).size(), 100u);
}

/**
 *  All of the above in one beamline: slit, sphere, mirror with slope errors, grating, foil, detector. Every element has
 *  an area that holds the beam and lies far from the other segments of the path, and the beam rises step by step
 *  (elevations 0, 0.1, 0.2, about 0.4), so every segment moves forwards along the final direction: no element is met
 *  out of order or twice.
 */
TEST_P(Pipeline_NonSequentialEquivalence, Chain) {
    Chain chain(randomPointSource(500));
    chain.pass(500, PI / 2, SlitBehavior{RectArea{1.0, 1.0}, std::nullopt}, RectArea{50.0, 50.0})
        .reflect(500, 0.05, MirrorBehavior{materials::bulk::Au, {}}, SphereCurvature{100000.0}, RectArea{50.0, 200.0})
        .reflect(1000, 0.05, MirrorBehavior{materials::bulk::Au, {}}, FlatCurvature{}, RectArea{50.0, 300.0}, SlopeError{1.0, 2.0})
        .reflect(1000, 0.1, GratingBehavior{.orderOfDiffraction = 1, .lineDensity = 100.0, .vls = {}}, FlatCurvature{}, RectArea{50.0, 300.0})
        .pass(500, PI / 4, FoilBehavior{.substrate = materials::bulk::Al, .substrateThickness = 50.0, .coating = {}}, RectArea{100.0, 100.0})
        .detect(500);
    const auto rays = expectModesAgree(chain.beamline, GetParam(), 29);
    EXPECT_GT(countType(rays, EventType::Absorbed), 0);
    EXPECT_GT(eventsAt(rays, 6).size(), 0u);
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_NonSequentialEquivalence, testing::ValuesIn(backends()), backendName);

// ---- non-sequential paths ----

class Pipeline_NonSequential : public testing::TestWithParam<DeviceType> {};

/**
 *  "The order of the objects does not matter": three detectors perpendicular to z, listed far (z = 300), near (100),
 *  middle (200), with the source last. Each ray along +z meets them in the order of distance: event 1 at the near one
 *  (object 1), 2 at the middle one (object 3), 3 at the far one (object 0), each at its local (x0, 0, 0), x0 the ray's
 *  start x; then nothing.
 */
TEST_P(Pipeline_NonSequential, ElementsAreHitInOrderOfDistance) {
    const int n         = 50;
    const auto beamline = Beamline{{detector(screenAt({0, 0, 300})), detector(screenAt({0, 0, 100})), detector(screenAt({0, 0, 200})), lineSource(n)}};
    const auto rays     = traceNonSequential(beamline, GetParam());
    const auto paths    = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    for (const auto& [path, events] : paths) {
        ASSERT_EQ(events.size(), 4u) << "path " << path;
        const int e  = events.at(0);
        const double x0 = rays.positionX[e];
        EXPECT_EQ(rays.objectId[e], 3);
        EXPECT_EQ(rays.eventType[e], EventType::Emitted);
        const int expectedObject[] = {1, 2, 0};
        for (int k = 1; k <= 3; ++k) {
            const int i = events.at(k);
            EXPECT_EQ(rays.objectId[i], expectedObject[k - 1]) << "path " << path << ", event " << k;
            EXPECT_EQ(rays.eventType[i], EventType::HitElement) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionX[i], x0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionY[i], 0.0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionZ[i], 0.0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
        }
    }
}

/**
 *  "The order of the objects does not matter", for the random beamline: listing it detector, mirror, source gives
 *  the same events as source, mirror, detector, with the object ids renumbered. With one source the path ids, and so
 *  the random draws, are the same. source_id is an index into Beamline::objects (Rays.h), so it is renumbered like
 *  object_id: 0 for every event of the forward trace, 2 for every event of the reversed one. The rest within
 *  MODE_TOLERANCE.
 */
TEST_P(Pipeline_NonSequential, ObjectOrderDoesNotMatter) {
    const auto source  = randomPointSource(300);
    const auto forward = traceNonSequential(randomBeamline(source), GetParam(), {.seed = 31});
    const auto reversed =
        traceNonSequential(Beamline{{detectorBehindMirror(), goldMirror(), asObject(source)}}, GetParam(), {.seed = 31});
    expectSourceId(forward, 0, "forward");
    expectSourceId(reversed, 2, "reversed");
    auto renumbered = reversed;
    for (auto& id : renumbered.objectId) id = 2 - id;
    for (auto& id : renumbered.sourceId) id = 2 - id;
    EXPECT_EQ(firstDifference(forward, renumbered, MODE_TOLERANCE), "");
    EXPECT_GT(eventsAt(forward, 2).size(), 150u);
}

/**
 *  A ray hits an element a second time, from its other face: a detector at z = 100 and a lossless mirror
 *  perpendicular to z at z = 200 behind it. A ray along +z passes the detector (event 1, travelling along its local
 *  -y), is reflected straight back (event 2, leaving along the mirror's local +y), passes the detector again from
 *  behind (event 3, local +y), at the same local (x0, 0, 0) each time, and goes back past the source, where there is
 *  nothing. The optical path grows by 100 mm from event to event.
 */
TEST_P(Pipeline_NonSequential, BackReflectionHitsDetectorAgain) {
    const int n         = 40;
    const auto beamline = Beamline{{lineSource(n), detector(screenAt({0, 0, 100})), surface(screenAt({0, 0, 200}), losslessMirror())}};
    const auto rays     = traceNonSequential(beamline, GetParam());
    const auto paths    = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    for (const auto& [path, events] : paths) {
        ASSERT_EQ(events.size(), 4u) << "path " << path;
        const double x0             = rays.positionX[events.at(0)];
        const int expectedObject[]  = {1, 2, 1};
        const double expectedDirY[] = {-1, 1, 1};
        for (int k = 1; k <= 3; ++k) {
            const int i = events.at(k);
            EXPECT_EQ(rays.objectId[i], expectedObject[k - 1]) << "path " << path << ", event " << k;
            EXPECT_EQ(rays.eventType[i], EventType::HitElement) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionX[i], x0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionY[i], 0.0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.positionZ[i], 0.0, POSITION_TOLERANCE) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.directionY[i], expectedDirY[k - 1], 1e-12) << "path " << path << ", event " << k;
            EXPECT_NEAR(rays.opticalPathLength[i] - rays.opticalPathLength[events.at(k - 1)], 100.0, POSITION_TOLERANCE)
                << "path " << path << ", event " << k;
        }
    }
}

/**
 *  The waveguide (see `waveguide`) of length 95 with the detector at z = 200: bounces at z = 10 (bottom), 30 (top),
 *  50, 70, 90 (bottom), so 5 bounces alternating between the mirrors, each at its z, then the detector at height
 *  y = -1 + 0.1 (200 - 90) = 10, its local z; 7 events in all, every one but the emission HitElement.
 */
TEST_P(Pipeline_NonSequential, WaveguideBouncesAsTheGeometrySays) {
    const double length = 95, detectorZ = 200;
    const int n         = 20;
    ASSERT_EQ(bounces(length), 5);
    const auto rays  = traceNonSequential(waveguide(n, length, detectorZ), GetParam());
    const auto paths = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    for (const auto& [path, events] : paths) {
        ASSERT_EQ(events.size(), 7u) << "path " << path;
        const double x0 = rays.positionX[events.at(0)];
        for (int k = 1; k <= 5; ++k) {
            SCOPED_TRACE("path " + std::to_string(path));
            expectBounce(rays, events.at(k), k, x0, length);
            EXPECT_EQ(rays.eventType[events.at(k)], EventType::HitElement);
        }
        const int last = events.at(6);
        EXPECT_EQ(rays.objectId[last], 3) << "path " << path;
        EXPECT_EQ(rays.eventType[last], EventType::HitElement) << "path " << path;
        EXPECT_NEAR(rays.positionX[last], x0, POSITION_TOLERANCE) << "path " << path;
        EXPECT_NEAR(rays.positionZ[last], heightAfter(length, detectorZ), POSITION_TOLERANCE) << "path " << path;
        EXPECT_NEAR(heightAfter(length, detectorZ), 10.0, 1e-12);
    }
}

/**
 *  maxEvents caps a path: in a waveguide of length 1000 a ray would bounce 50 times. With maxEvents = 10 it records
 *  exactly 10 events, path_event_id 0 .. 9: the emission, bounces 1 to 8 as the geometry says, and bounce 9 as its last
 *  event, TooManyEvents, since the ray would still hit an element ("a ray that reaches it with a hit and would
 *  still hit an element ends there, that hit's event TooManyEvents").
 */
TEST_P(Pipeline_NonSequential, MaxEventsCapsAPath) {
    const double length = 1000;
    const int n = 10, maxEvents = 10;
    ASSERT_EQ(bounces(length), 50);
    const auto rays  = traceNonSequential(waveguide(n, length, 1100), GetParam(), {.maxEvents = maxEvents});
    const auto paths = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    for (const auto& [path, events] : paths) {
        SCOPED_TRACE("path " + std::to_string(path));
        ASSERT_EQ(static_cast<int>(events.size()), maxEvents);
        EXPECT_EQ(events.begin()->first, 0);
        EXPECT_EQ(events.rbegin()->first, maxEvents - 1);
        const double x0 = rays.positionX[events.at(0)];
        for (int k = 1; k < maxEvents; ++k) {
            expectBounce(rays, events.at(k), k, x0, length);
            EXPECT_EQ(rays.eventType[events.at(k)], k == maxEvents - 1 ? EventType::TooManyEvents : EventType::HitElement) << "event " << k;
        }
    }
}

/**
 *  "nullopt: 8 + 2 * the number of objects": the waveguide has 4 objects, so a ray that would bounce 50 times records
 *  16 events, the last TooManyEvents.
 */
TEST_P(Pipeline_NonSequential, DefaultMaxEventsIsEightPlusTwicePerObject) {
    const int n      = 10;
    const auto rays  = traceNonSequential(waveguide(n, 1000, 1100), GetParam());
    const auto paths = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    for (const auto& [path, events] : paths) {
        ASSERT_EQ(events.size(), 16u) << "path " << path;
        EXPECT_EQ(events.rbegin()->first, 15) << "path " << path;
        EXPECT_EQ(rays.eventType[events.rbegin()->second], EventType::TooManyEvents) << "path " << path;
        for (int k = 1; k < 15; ++k) EXPECT_EQ(rays.eventType[events.at(k)], EventType::HitElement) << "path " << path << ", event " << k;
    }
}

/**
 *  The edge of maxEvents. The short waveguide's path has exactly 7 events (emission, 5 bounces, detector) and then
 *  hits nothing. With maxEvents = 7 or 8 it ends naturally: 7 events, the last HitElement at the detector, not
 *  TooManyEvents. With maxEvents = 6 the ray reaches the cap at bounce 5 and would still hit the detector: 6 events,
 *  the last TooManyEvents, on the bottom mirror (object 1).
 *
 *  Absorption ends a path too: a detector at z = 100 and a slit at z = 200 whose opening misses the ray make 3 events,
 *  the last Absorbed; with maxEvents = 3 it stays Absorbed, since an absorbed ray would not hit anything more.
 */
TEST_P(Pipeline_NonSequential, PathEndingNaturallyAtMaxEventsIsNotTooManyEvents) {
    const auto beamline = waveguide(10, 95, 200);
    for (const int maxEvents : {7, 8}) {
        const auto paths = [&] {
            const auto rays = traceNonSequential(beamline, GetParam(), {.maxEvents = maxEvents});
            for (const auto& [path, events] : eventsByPath(rays)) {
                EXPECT_EQ(events.size(), 7u) << "maxEvents " << maxEvents << ", path " << path;
                const int last = events.rbegin()->second;
                EXPECT_EQ(rays.objectId[last], 3) << "maxEvents " << maxEvents << ", path " << path;
                EXPECT_EQ(rays.eventType[last], EventType::HitElement) << "maxEvents " << maxEvents << ", path " << path;
            }
            return eventsByPath(rays).size();
        }();
        EXPECT_EQ(paths, 10u);
    }
    {
        const auto rays  = traceNonSequential(beamline, GetParam(), {.maxEvents = 6});
        const auto paths = eventsByPath(rays);
        EXPECT_EQ(paths.size(), 10u);
        for (const auto& [path, events] : paths) {
            ASSERT_EQ(events.size(), 6u) << "maxEvents 6, path " << path;
            const int last = events.rbegin()->second;
            EXPECT_EQ(rays.objectId[last], 1) << "maxEvents 6, path " << path;
            EXPECT_EQ(rays.eventType[last], EventType::TooManyEvents) << "maxEvents 6, path " << path;
        }
    }
    {
        // the opening (0.5 x 0.5 mm, 10 mm off the beam) is never met by the rays at x = 0
        const auto slit      = surface(screenAt({10, 0, 200}), SlitBehavior{RectArea{0.5, 0.5}, std::nullopt}, FlatCurvature{}, RectArea{50.0, 50.0});
        const auto beamline2 = Beamline{{pointSource(10), detector(screenAt({0, 0, 100})), slit}};
        for (const auto maxEvents : {std::optional<int>{}, std::optional<int>{3}}) {
            const auto rays  = traceNonSequential(beamline2, GetParam(), {.maxEvents = maxEvents});
            const auto paths = eventsByPath(rays);
            EXPECT_EQ(paths.size(), 10u);
            for (const auto& [path, events] : paths) {
                ASSERT_EQ(events.size(), 3u) << "maxEvents " << maxEvents.value_or(-1) << ", path " << path;
                const int last = events.rbegin()->second;
                EXPECT_EQ(rays.objectId[last], 2);
                EXPECT_EQ(rays.eventType[last], EventType::Absorbed) << "maxEvents " << maxEvents.value_or(-1) << ", path " << path;
            }
        }
    }
}

/**
 *  maxEvents = 1, the least valid value: "The emission stays Emitted: with 1, a path records only its emission"
 *  (TraceModeNonSequential::maxEvents). So a ray that would still hit an element (the waveguide's bottom mirror) has
 *  exactly one event, its emission, Emitted; and so has a ray with nothing ahead of it.
 */
TEST_P(Pipeline_NonSequential, MaxEventsOneRecordsOnlyTheEmission) {
    {
        const auto rays  = traceNonSequential(waveguide(10, 95, 200), GetParam(), {.maxEvents = 1});
        const auto paths = eventsByPath(rays);
        EXPECT_EQ(paths.size(), 10u);
        for (const auto& [path, events] : paths) {
            ASSERT_EQ(events.size(), 1u) << "path " << path;
            const int e = events.at(0);
            EXPECT_EQ(rays.objectId[e], 0);
            EXPECT_EQ(rays.eventType[e], EventType::Emitted) << "path " << path;
        }
    }
    {
        // the detector is behind the source: nothing is ahead of the rays
        const auto rays = traceNonSequential(Beamline{{pointSource(10), detector(screenAt({0, 0, -100}))}}, GetParam(), {.maxEvents = 1});
        EXPECT_EQ(rays.size(), 10);
        for (const auto t : rays.eventType) EXPECT_EQ(t, EventType::Emitted);
    }
}

/**
 *  maxEvents is ">= 1"; Tracer.h's documentation of the params and the task: maxEvents < 1 is rejected with
 *  InvalidInputError, before anything is traced.
 */
TEST_P(Pipeline_NonSequential, MaxEventsBelowOneThrows) {
    const auto beamline = waveguide(10, 95, 200);
    for (const int maxEvents : {0, -1})
        EXPECT_THROW(traceNonSequential(beamline, GetParam(), {.maxEvents = maxEvents}), InvalidInputError) << "maxEvents " << maxEvents;
}

/**
 *  "there may be any number of sources, anywhere among them": detector D1 at z = 100 (object 0), source S1 at the
 *  origin emitting along +z (object 1, 30 rays), detector D2 at z = 300 (object 2), source S2 at z = 400 emitting along
 *  -z (object 3, 20 rays). S1's rays: emission at object 1, D1, D2. S2's rays: emission at object 3, D2 (from its back
 *  face), D1 (from its back face). Each detector hit at local (x0, 0, 0). Rays.h: path_id numbers the sources' rays one
 *  after another in beamline order, so S1's rays are paths 0 .. 29 and S2's 30 .. 49. source_id is the index in
 *  Beamline::objects of the source that emitted the ray, the same for every event of the path: 1 for S1's paths, 3 for
 *  S2's, and the emission's object_id ("at the emission, the source") equals it.
 */
TEST_P(Pipeline_NonSequential, SeveralSourcesAnywhere) {
    const int n1 = 30, n2 = 20;
    auto s2            = lineSource(n2);
    s2.globalTransform = placeRotatedAboutX({0, 0, 400}, PI);  // local z = -z
    const auto beamline = Beamline{{detector(screenAt({0, 0, 100})), lineSource(n1), detector(screenAt({0, 0, 300})), s2}};
    const auto rays     = traceNonSequential(beamline, GetParam());
    const auto paths    = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n1 + n2);
    for (const auto& [path, events] : paths) {
        SCOPED_TRACE("path " + std::to_string(path));
        ASSERT_EQ(events.size(), 3u);
        const bool first = path < n1;
        const int e      = events.at(0);
        EXPECT_EQ(rays.objectId[e], first ? 1 : 3);
        EXPECT_EQ(rays.eventType[e], EventType::Emitted);
        EXPECT_EQ(rays.sourceId[e], rays.objectId[e]) << "the emission is at the source that emitted the ray";
        for (const auto& [eventId, i] : events) EXPECT_EQ(rays.sourceId[i], first ? 1 : 3) << "event " << eventId;
        const double x0 = rays.positionX[e];  // both sources' local x is the global x
        const int expectedObject[] = {first ? 0 : 2, first ? 2 : 0};
        for (int k = 1; k <= 2; ++k) {
            const int i = events.at(k);
            EXPECT_EQ(rays.objectId[i], expectedObject[k - 1]) << "event " << k;
            EXPECT_EQ(rays.eventType[i], EventType::HitElement) << "event " << k;
            EXPECT_NEAR(rays.positionX[i], x0, POSITION_TOLERANCE) << "event " << k;
            EXPECT_NEAR(rays.positionZ[i], 0.0, POSITION_TOLERANCE) << "event " << k;
            // the detectors face -z: S1's rays arrive along their local -y, S2's along local +y
            EXPECT_NEAR(rays.directionY[i], first ? -1.0 : 1.0, 1e-12) << "event " << k;
        }
    }
}

/**
 *  "until it hits none": a ray with no element ahead records only its emission. A 2 x 2 mm detector at z = 100 and an
 *  unlimited one behind the source at z = -100: the rays of the 10 mm wide fan with |x| > 1 miss the small one and
 *  have nothing ahead (the other detector is behind them), so they have exactly one event, Emitted; those with
 *  |x| < 1 hit the small detector and end after it. Rays within 1e-6 mm of the edge are not judged.
 */
TEST_P(Pipeline_NonSequential, RayHittingNothingRecordsOnlyItsEmission) {
    const int n         = 200;
    const auto beamline = Beamline{{lineSource(n), detector(screenAt({0, 0, 100}), RectArea{2.0, 2.0}), detector(screenAt({0, 0, -100}))}};
    const auto rays     = traceNonSequential(beamline, GetParam(), {.seed = 32});
    const auto paths    = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    int outside = 0;
    for (const auto& [path, events] : paths) {
        const double x = rays.positionX[events.at(0)];
        if (std::abs(std::abs(x) - 1.0) < 1e-6) continue;
        const bool inside = std::abs(x) < 1.0;
        outside += !inside;
        ASSERT_EQ(events.size(), inside ? 2u : 1u) << "path " << path << ", x = " << x;
        EXPECT_EQ(rays.eventType[events.at(0)], EventType::Emitted) << "path " << path;
        if (inside) { EXPECT_EQ(rays.objectId[events.at(1)], 1) << "path " << path; }
    }
    EXPECT_GT(outside, 0);
}

/**
 *  Unlike sequential tracing (Pipeline_Sequential.RayMissingAnElementEndsThere), missing an element does not end a
 *  ray: it goes on to the nearest element ahead of it. A 2 x 2 mm detector at z = 100 and an unlimited one at z = 200:
 *  rays with |x| < 1 hit both, the others only the unlimited one, as their event 1.
 */
TEST_P(Pipeline_NonSequential, MissingAnElementDoesNotEndTheRay) {
    const int n         = 200;
    const auto beamline = Beamline{{lineSource(n), detector(screenAt({0, 0, 100}), RectArea{2.0, 2.0}), detector(screenAt({0, 0, 200}))}};
    const auto rays     = traceNonSequential(beamline, GetParam(), {.seed = 33});
    const auto paths    = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    int outside = 0;
    for (const auto& [path, events] : paths) {
        const double x = rays.positionX[events.at(0)];
        if (std::abs(std::abs(x) - 1.0) < 1e-6) continue;
        const bool inside = std::abs(x) < 1.0;
        outside += !inside;
        ASSERT_EQ(events.size(), inside ? 3u : 2u) << "path " << path << ", x = " << x;
        EXPECT_EQ(rays.objectId[events.rbegin()->second], 2) << "path " << path;
        EXPECT_EQ(rays.eventType[events.rbegin()->second], EventType::HitElement) << "path " << path;
    }
    EXPECT_GT(outside, 0);
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_NonSequential, testing::ValuesIn(backends()), backendName);

// ---- batching ----

class Pipeline_NonSequentialBatching : public testing::TestWithParam<DeviceType> {};

/**
 *  TraceParams::maxBatchSize is "a memory knob only: the result is bit identical for any batch size", in either mode.
 *  A waveguide of length 200 with random angles (psi uniform in about 0.05 .. 0.15 rad) gives paths of different
 *  lengths, some capped by maxEvents, and the random beamline adds absorption; 400 rays in batches of 64 and 7 leave
 *  a partial last batch, and 20 rays are traced one per batch.
 */
TEST_P(Pipeline_NonSequentialBatching, ResultIndependentOfBatchSize) {
    auto guide            = waveguide(400, 200, 300);
    auto& source          = std::get<PointSource>(guide.objects[0]);
    source.rayAngle[1]    = UniformDistribution{0.1, 0.1};
    const auto beamlines  = std::vector<Beamline>{guide, randomBeamline(randomPointSource(400))};
    for (size_t b = 0; b < beamlines.size(); ++b) {
        const auto reference = traceNonSequential(beamlines[b], GetParam(), {.seed = 34});
        ASSERT_GT(reference.size(), 400);
        for (const int batch : {1000, 64, 7}) {
            const auto rays = traceNonSequential(beamlines[b], GetParam(), {.seed = 34, .maxBatchSize = batch});
            EXPECT_EQ(firstDifference(reference, rays), "") << "beamline " << b << ", maxBatchSize " << batch;
        }
    }
    auto few = guide;
    std::get<PointSource>(few.objects[0]).numRays = 20;
    const auto reference = traceNonSequential(few, GetParam(), {.seed = 35});
    EXPECT_EQ(firstDifference(reference, traceNonSequential(few, GetParam(), {.seed = 35, .maxBatchSize = 1})), "");
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_NonSequentialBatching, testing::ValuesIn(backends()), backendName);
