#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>
#include <vector>

#include "pipeline/PipelineSupport.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::pipeline;

namespace {

/// the path ids of the rays that have an event at `objectId`
std::set<int32_t> pathsAt(const Rays& rays, const int objectId) {
    std::set<int32_t> result;
    for (const int i : eventsAt(rays, objectId)) result.insert(rays.pathId[i]);
    return result;
}

/// a point source with origin x uniform in [-5, 5], everything else fixed: a flat fan of parallel rays along z
PointSource lineSource(const int numRays) {
    auto source      = pointSource(numRays);
    source.rayOrigin = {UniformDistribution{0.0, 10.0}, 0.0, 0.0};
    return source;
}

}  // namespace

// ---- ray counts and path ids ----

class Pipeline_RayCounts : public testing::TestWithParam<DeviceType> {};

/**
 *  A point source emits exactly numRays rays, each one Emitted event at the source (object 0, path_event_id 0).
 *  Assumption: path_id numbers the rays of a trace 0 .. numRays - 1, so the path ids are exactly that range.
 */
TEST_P(Pipeline_RayCounts, PointSourceEmitsNumRaysWithPathIdsZeroToN) {
    const int n     = 777;
    const auto rays = trace(randomBeamline(randomPointSource(n)), GetParam(), {.seed = 3});
    ASSERT_TRUE(rays.isValid());
    std::set<int32_t> emitted;
    for (int i = 0; i < rays.size(); ++i)
        if (rays.eventType[i] == EventType::Emitted) {
            EXPECT_EQ(rays.objectId[i], 0);
            EXPECT_EQ(rays.pathEventId[i], 0);
            EXPECT_TRUE(emitted.insert(rays.pathId[i]).second) << "two emissions on path " << rays.pathId[i];
        }
    EXPECT_EQ(static_cast<int>(emitted.size()), n);
    std::set<int32_t> all(rays.pathId.begin(), rays.pathId.end());
    EXPECT_EQ(all, emitted) << "every event belongs to an emitted ray";
    ASSERT_FALSE(all.empty());
    EXPECT_EQ(*all.begin(), 0);
    EXPECT_EQ(*all.rbegin(), n - 1);
}

/**
 *  ProductSource::numRays() is documented as numRaysPerCombination times the number of values of every distribution:
 *  4 * 3 * 2 * 2 = 48 here, and the trace emits exactly that many rays.
 */
TEST_P(Pipeline_RayCounts, ProductSourceEmitsAllCombinations) {
    const auto source = productSource(4);
    EXPECT_EQ(source.numRays(), 48);
    const auto rays = trace(Beamline{{source, detector(screenAt({0, 0, 100}))}}, GetParam());
    int emitted     = 0;
    for (const auto t : rays.eventType) emitted += t == EventType::Emitted;
    EXPECT_EQ(emitted, 48);
}

/**
 *  Every combination of a product source's values is emitted exactly numRaysPerCombination times. The multiset is
 *  checked here, the order of the combinations over path ids in pipeline/ProductSource.cpp: origin x and energy are
 *  read directly, the vertical angle psi from the direction, dir_y = -sin psi.
 */
TEST_P(Pipeline_RayCounts, ProductSourceEmitsEachCombinationNumRaysPerCombinationTimes) {
    const int perCombination = 3;
    const auto rays          = trace(Beamline{{productSource(perCombination), detector(screenAt({0, 0, 100}))}}, GetParam());
    std::map<std::tuple<double, double, double>, int> counts;
    for (const int i : eventsAt(rays, 0)) {
        const double psi = -std::asin(rays.directionY[i]);
        // round to the grid of values, after checking the value is on it
        const double x = std::round(rays.positionX[i] * 2) / 2, p = std::round(psi * 1e3) * 1e-3, e = std::round(rays.energy[i]);
        EXPECT_NEAR(rays.positionX[i], x, 1e-12);
        EXPECT_NEAR(psi, p, 1e-12);
        EXPECT_NEAR(rays.energy[i], e, 1e-12);
        ++counts[{x, p, e}];
    }
    EXPECT_EQ(counts.size(), 12u);
    for (const double x : {-0.5, 0.0, 0.5})
        for (const double p : {-1e-3, 1e-3})
            for (const double e : {90.0, 110.0}) EXPECT_EQ((counts[{x, p, e}]), perCombination) << "x " << x << ", psi " << p << ", energy " << e;
}

/**
 *  A source with no rays is valid and gives an empty, valid result, not an error.
 */
TEST_P(Pipeline_RayCounts, ZeroRaysGiveEmptyResult) {
    const auto rays = trace(randomBeamline(randomPointSource(0)), GetParam());
    EXPECT_EQ(rays.size(), 0);
    EXPECT_TRUE(rays.isValid());
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_RayCounts, testing::ValuesIn(backends()), backendName);

// ---- event bookkeeping ----

class Pipeline_Events : public testing::TestWithParam<DeviceType> {};

/**
 *  The README's sequential contract, per ray: event 0 is Emitted at the source, path_event_id counts up from 0 without
 *  gaps, the objects are visited in beamline order and each at most once, and only the last event may end the ray
 *  (Absorbed, FatalError, ...); all events before it are Emitted or HitElement. In source, mirror, detector with
 *  unlimited areas a ray that is not absorbed by the mirror hits all three.
 */
TEST_P(Pipeline_Events, EventsOfAPathAreOrderedAndSequential) {
    const int n      = 500;
    const auto rays  = trace(randomBeamline(randomPointSource(n)), GetParam(), {.seed = 9});
    const auto paths = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    int complete = 0;
    for (const auto& [path, events] : paths) {
        int expectedId = 0, lastObject = -1;
        for (const auto& [eventId, i] : events) {
            ASSERT_EQ(eventId, expectedId++) << "path " << path << ": path_event_id has a gap";
            EXPECT_GT(rays.objectId[i], lastObject) << "path " << path << ": objects out of order";
            lastObject = rays.objectId[i];
            if (eventId == 0) {
                EXPECT_EQ(rays.eventType[i], EventType::Emitted) << "path " << path;
                EXPECT_EQ(rays.objectId[i], 0) << "path " << path;
            } else if (eventId + 1 < static_cast<int>(events.size())) {
                EXPECT_EQ(rays.eventType[i], EventType::HitElement) << "path " << path << ", event " << eventId;
            }
        }
        const int last = events.rbegin()->second;
        if (events.size() == 3) {
            EXPECT_EQ(rays.objectId[last], 2);
            EXPECT_EQ(rays.eventType[last], EventType::HitElement);
            ++complete;
        } else {
            // a ray that did not reach the detector ended at the mirror, and says why
            EXPECT_EQ(events.size(), 2u) << "path " << path;
            EXPECT_EQ(rays.objectId[last], 1) << "path " << path;
            EXPECT_NE(rays.eventType[last], EventType::HitElement) << "path " << path << " stopped at the mirror without a reason";
        }
    }
    EXPECT_GT(complete, n / 2) << "gold at 50 mrad and 100 eV reflects most rays";
}

/**
 *  Each event knows its object: object_id is the index into beamline.objects, and the event at the detector has its
 *  position on the detector surface, which lies in the local xz plane (y = 0, within 1e-9 mm).
 */
TEST_P(Pipeline_Events, ObjectIdIsTheBeamlineIndex) {
    const auto rays = trace(Beamline{{lineSource(100), detector(screenAt({0, 0, 100})), detector(screenAt({0, 0, 250}))}}, GetParam());
    EXPECT_EQ(eventsAt(rays, 0).size(), 100u);
    EXPECT_EQ(eventsAt(rays, 1).size(), 100u);
    EXPECT_EQ(eventsAt(rays, 2).size(), 100u);
    for (const int obj : {1, 2})
        for (const int i : eventsAt(rays, obj)) EXPECT_NEAR(rays.positionY[i], 0.0, 1e-9);
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_Events, testing::ValuesIn(backends()), backendName);

// ---- record masks ----

class Pipeline_RecordMask : public testing::TestWithParam<DeviceType> {};

/**
 *  objectRecordMask only decides what is written, not what is traced: with the mirror unrecorded there are no events
 *  at it, and the events at the source and the detector are those of the full trace. Since it is not documented
 *  whether path_event_id counts unrecorded events, events are matched by (path_id, object_id) and path_event_id is
 *  not compared.
 */
TEST_P(Pipeline_RecordMask, UnrecordedObjectHasNoEventsOthersUnaffected) {
    const auto beamline = randomBeamline(randomPointSource(300));
    const auto full     = trace(beamline, GetParam(), {.seed = 11});
    const auto masked   = trace(beamline, GetParam(), {.seed = 11, .objectRecordMask = {true, false, true}});
    ASSERT_TRUE(masked.isValid());
    EXPECT_TRUE(eventsAt(masked, 1).empty());

    std::map<std::pair<int, int>, int> fullIndex;
    for (int i = 0; i < full.size(); ++i)
        if (full.objectId[i] != 1) fullIndex[{full.pathId[i], full.objectId[i]}] = i;
    ASSERT_EQ(static_cast<int>(fullIndex.size()), masked.size());
    for (int j = 0; j < masked.size(); ++j) {
        const auto it = fullIndex.find({masked.pathId[j], masked.objectId[j]});
        ASSERT_NE(it, fullIndex.end()) << "path " << masked.pathId[j] << " object " << masked.objectId[j];
        const int i = it->second;
        EXPECT_EQ(full.positionX[i], masked.positionX[j]);
        EXPECT_EQ(full.positionY[i], masked.positionY[j]);
        EXPECT_EQ(full.directionZ[i], masked.directionZ[j]);
        EXPECT_EQ(full.energy[i], masked.energy[j]);
        EXPECT_EQ(full.electricFieldX[i], masked.electricFieldX[j]);
        EXPECT_EQ(full.opticalPathLength[i], masked.opticalPathLength[j]);
        EXPECT_EQ(full.eventType[i], masked.eventType[j]);
    }
}

/**
 *  The source is an object like any other: unrecorded, it has no emission events, and the rest is unaffected in count.
 */
TEST_P(Pipeline_RecordMask, UnrecordedSourceHasNoEmissionEvents) {
    const auto beamline = randomBeamline(randomPointSource(200));
    const auto full     = trace(beamline, GetParam(), {.seed = 12});
    const auto masked   = trace(beamline, GetParam(), {.seed = 12, .objectRecordMask = {false, true, true}});
    EXPECT_TRUE(eventsAt(masked, 0).empty());
    EXPECT_EQ(eventsAt(masked, 1).size(), eventsAt(full, 1).size());
    EXPECT_EQ(eventsAt(masked, 2).size(), eventsAt(full, 2).size());
    EXPECT_EQ(pathsAt(masked, 2), pathsAt(full, 2));
}

/**
 *  An empty object mask records every object (TraceParams::objectRecordMask): the same events as a mask with one true
 *  per object.
 */
TEST_P(Pipeline_RecordMask, EmptyMaskRecordsEveryObject) {
    const auto beamline = randomBeamline(randomPointSource(200));
    const auto all      = trace(beamline, GetParam(), {.seed = 13, .objectRecordMask = {true, true, true}});
    const auto empty    = trace(beamline, GetParam(), {.seed = 13, .objectRecordMask = {}});
    ASSERT_EQ(empty.size(), all.size());
    for (int object = 0; object < 3; ++object) EXPECT_EQ(eventsAt(empty, object).size(), eventsAt(all, object).size());
    EXPECT_EQ(empty.positionX, all.positionX);
    EXPECT_EQ(empty.pathId, all.pathId);
}

/**
 *  Nothing recorded, nothing returned: an all false object mask gives an empty, valid result.
 */
TEST_P(Pipeline_RecordMask, NoObjectRecordedGivesEmptyResult) {
    const auto rays = trace(randomBeamline(randomPointSource(100)), GetParam(), {.objectRecordMask = {false, false, false}});
    EXPECT_EQ(rays.size(), 0);
    EXPECT_TRUE(rays.isValid());
}

/**
 *  attrRecordMask selects columns: exactly the requested ones hold data (Rays::attrMask() equals the mask), all of the
 *  same length as the full trace, and with the full trace's values. Order is undocumented, so the values are compared
 *  as sorted rows. An empty mask records nothing.
 */
TEST_P(Pipeline_RecordMask, AttrMaskFillsExactlyThoseColumns) {
    const auto beamline = randomBeamline(randomPointSource(200));
    const auto full     = trace(beamline, GetParam(), {.seed = 13});
    for (const auto mask :
         {RayAttrMask::Position | RayAttrMask::Energy, RayAttrMask::PathId, RayAttrMask::EventType | RayAttrMask::ObjectId | RayAttrMask::Direction,
          RayAttrMask::ElectricField | RayAttrMask::OpticalPathLength | RayAttrMask::RngCtr, ~RayAttrMask::PathEventId, RayAttrMask::Empty}) {
        const auto rays = trace(beamline, GetParam(), {.seed = 13, .attrRecordMask = mask});
        EXPECT_EQ(rays.attrMask(), mask);
        EXPECT_TRUE(rays.isValid()) << mask;
        EXPECT_EQ(rays.size(), mask == RayAttrMask::Empty ? 0 : full.size()) << mask;
        if (containsAllOf(mask, RayAttrMask::Position | RayAttrMask::Energy) && rays.isValid()) {
            using Row = std::tuple<double, double, double, double>;
            std::vector<Row> a, b;
            for (int i = 0; i < full.size(); ++i) a.emplace_back(full.positionX[i], full.positionY[i], full.positionZ[i], full.energy[i]);
            for (int i = 0; i < rays.size(); ++i) b.emplace_back(rays.positionX[i], rays.positionY[i], rays.positionZ[i], rays.energy[i]);
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            EXPECT_EQ(a, b) << mask;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_RecordMask, testing::ValuesIn(backends()), backendName);

// ---- sequential tracing ----

class Pipeline_Sequential : public testing::TestWithParam<DeviceType> {};

/**
 *  In sequential tracing a ray that misses the next element ends there: nothing is recorded for the miss, and it does
 *  not reach the elements after it (a ray that hit something past the element it missed would not be correct
 *  physics; see the README). A 2 x 2 mm detector in a 10 mm wide fan of parallel rays is hit by exactly the rays with
 *  |x| < 1; those reach the unlimited detector behind it, the others end with their emission. Assumption: RectArea is
 *  centered on the element's origin, width along local x. Rays within 1e-6 mm of the edge are not judged.
 */
TEST_P(Pipeline_Sequential, RayMissingAnElementEndsThere) {
    const int n     = 400;
    const auto rays = trace(Beamline{{lineSource(n), detector(screenAt({0, 0, 100}), RectArea{2.0, 2.0}), detector(screenAt({0, 0, 200}))}},
                            GetParam(), {.seed = 14});
    std::map<int32_t, double> startX;
    for (const int i : eventsAt(rays, 0)) startX[rays.pathId[i]] = rays.positionX[i];
    ASSERT_EQ(static_cast<int>(startX.size()), n);
    const auto hitSmall = pathsAt(rays, 1);
    const auto hitLarge = pathsAt(rays, 2);
    const auto paths    = eventsByPath(rays);
    int inside          = 0;
    for (const auto& [path, x] : startX) {
        if (std::abs(std::abs(x) - 1.0) < 1e-6) continue;
        const bool shouldHit = std::abs(x) < 1.0;
        inside += shouldHit;
        EXPECT_EQ(hitSmall.count(path) == 1, shouldHit) << "path " << path << " starts at x = " << x;
        EXPECT_EQ(hitLarge.count(path) == 1, shouldHit) << "path " << path << " starts at x = " << x;
        if (!shouldHit) { EXPECT_EQ(paths.at(path).size(), 1u) << "a ray that misses records no event for the miss"; }
    }
    EXPECT_GT(inside, 0);
}

/**
 *  SlitBehavior documents: a ray outside the opening is absorbed. Expected: such a ray's event at the slit is
 *  EventType::Absorbed and it has no later events; a ray inside the opening hits the slit (HitElement) and reaches
 *  the detector behind it.
 */
TEST_P(Pipeline_Sequential, SlitAbsorbsRaysOutsideTheOpening) {
    const int n      = 400;
    const auto slit  = surface(screenAt({0, 0, 100}), SlitBehavior{RectArea{2.0, 2.0}, std::nullopt});
    const auto rays  = trace(Beamline{{lineSource(n), slit, detector(screenAt({0, 0, 200}))}}, GetParam(), {.seed = 15});
    const auto paths = eventsByPath(rays);
    ASSERT_EQ(static_cast<int>(paths.size()), n);
    int inside = 0, outside = 0;
    for (const auto& [path, events] : paths) {
        const double x = rays.positionX[events.at(0)];
        if (std::abs(std::abs(x) - 1.0) < 1e-6) continue;
        ASSERT_GE(events.size(), 2u) << "path " << path << " (x = " << x << ") has no event at the slit";
        const int atSlit = events.at(1);
        EXPECT_EQ(rays.objectId[atSlit], 1);
        if (std::abs(x) < 1.0) {
            ++inside;
            EXPECT_EQ(rays.eventType[atSlit], EventType::HitElement) << "path " << path << ", x = " << x;
            EXPECT_EQ(events.size(), 3u) << "path " << path << ", x = " << x;
        } else {
            ++outside;
            EXPECT_EQ(rays.eventType[atSlit], EventType::Absorbed) << "path " << path << ", x = " << x;
            EXPECT_EQ(events.size(), 2u) << "path " << path << ", x = " << x << ": an absorbed ray goes on";
        }
    }
    EXPECT_GT(inside, 0);
    EXPECT_GT(outside, 0);
}

/**
 *  SlitBehavior documents: a ray inside the beamstop is absorbed. With a 4 mm opening and a 1 mm stop, rays with
 *  |x| < 0.5 are absorbed at the slit, rays with 0.5 < |x| < 2 pass on to the detector.
 */
TEST_P(Pipeline_Sequential, SlitBeamstopAbsorbsRaysInsideIt) {
    const int n      = 400;
    const auto slit  = surface(screenAt({0, 0, 100}), SlitBehavior{RectArea{4.0, 4.0}, DiffractiveArea{RectArea{1.0, 1.0}}});
    const auto rays  = trace(Beamline{{lineSource(n), slit, detector(screenAt({0, 0, 200}))}}, GetParam(), {.seed = 16});
    const auto paths = eventsByPath(rays);
    int stopped = 0, passed = 0;
    for (const auto& [path, events] : paths) {
        const double x  = rays.positionX[events.at(0)];
        const double ax = std::abs(x);
        if (std::abs(ax - 0.5) < 1e-6 || std::abs(ax - 2.0) < 1e-6 || ax > 2.0) continue;
        ASSERT_GE(events.size(), 2u) << "path " << path;
        const int atSlit = events.at(1);
        if (ax < 0.5) {
            ++stopped;
            EXPECT_EQ(rays.eventType[atSlit], EventType::Absorbed) << "path " << path << ", x = " << x;
            EXPECT_EQ(events.size(), 2u) << "path " << path << ", x = " << x;
        } else {
            ++passed;
            EXPECT_EQ(rays.eventType[atSlit], EventType::HitElement) << "path " << path << ", x = " << x;
            EXPECT_EQ(events.size(), 3u) << "path " << path << ", x = " << x;
        }
    }
    EXPECT_GT(stopped, 0);
    EXPECT_GT(passed, 0);
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_Sequential, testing::ValuesIn(backends()), backendName);
