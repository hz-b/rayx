#include <gtest/gtest.h>

#include <set>
#include <vector>

#include "pipeline/PipelineSupport.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::pipeline;

// ---- batching ----

class Pipeline_Batching : public testing::TestWithParam<DeviceType> {};

/**
 *  The batch size is a memory knob, not a physics one: each ray is a function of the seed and its own index, so
 *  tracing a random beamline (point source, mirror, detector) in batches of 1000, 64 or 7 rays, or unbatched, must give
 *  bit identical events. 400 rays make 7 and 64 leave a partial last batch.
 */
TEST_P(Pipeline_Batching, ResultIndependentOfBatchSize) {
    const auto beamline  = randomBeamline(randomPointSource(400));
    const auto reference = trace(beamline, GetParam(), {.seed = 42});
    ASSERT_GT(reference.size(), 400);
    for (const int batch : {1000, 64, 7}) {
        const auto rays = trace(beamline, GetParam(), {.seed = 42, .maxBatchSize = batch});
        EXPECT_EQ(firstDifference(reference, rays), "") << "maxBatchSize " << batch;
    }
}

/**
 *  The extreme case of the above: one ray per batch. Few rays, because every batch is a kernel launch.
 */
TEST_P(Pipeline_Batching, BatchSizeOneMatchesUnbatched) {
    const auto beamline  = randomBeamline(randomPointSource(20));
    const auto reference = trace(beamline, GetParam(), {.seed = 43});
    const auto rays      = trace(beamline, GetParam(), {.seed = 43, .maxBatchSize = 1});
    EXPECT_EQ(firstDifference(reference, rays), "");
}

/**
 *  The same for a product source, whose ray index decides its combination of values: batching must not shift which
 *  ray gets which combination.
 */
TEST_P(Pipeline_Batching, ProductSourceIndependentOfBatchSize) {
    const auto beamline  = randomBeamline(productSource(5));  // 60 rays
    const auto reference = trace(beamline, GetParam(), {.seed = 44});
    for (const int batch : {64, 7, 1}) {
        const auto rays = trace(beamline, GetParam(), {.seed = 44, .maxBatchSize = batch});
        EXPECT_EQ(firstDifference(reference, rays), "") << "maxBatchSize " << batch;
    }
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_Batching, testing::ValuesIn(backends()), backendName);

// ---- determinism ----

class Pipeline_Determinism : public testing::TestWithParam<DeviceType> {};

/**
 *  A trace is reproducible: the same beamline with the same seed gives bit identical events, also from a fresh Tracer.
 */
TEST_P(Pipeline_Determinism, SameSeedSameRays) {
    const auto beamline = randomBeamline(randomPointSource(500));
    const auto a        = trace(beamline, GetParam(), {.seed = 7});
    const auto b        = trace(beamline, GetParam(), {.seed = 7});
    EXPECT_EQ(firstDifference(a, b), "");
}

/**
 *  A Tracer keeps no state between traces that leaks into the result: tracing twice with one Tracer gives the same as
 *  tracing once.
 */
TEST_P(Pipeline_Determinism, TracerReuseGivesSameRays) {
    const auto beamline = randomBeamline(randomPointSource(300));
    const auto params   = TraceParams{.seed             = 8,
                                      .traceMode        = TraceModeSequential{},
                                      .objectRecordMask = {true, true, true},
                                      .attrRecordMask   = RayAttrMask::All,
                                      .maxBatchSize     = std::nullopt};
    auto tracer         = Tracer(DeviceConfig(GetParam()));
    const auto a        = tracer.trace(beamline, params);
    const auto b        = tracer.trace(beamline, params);
    EXPECT_EQ(firstDifference(a, b), "");
}

/**
 *  The seed is what makes a random source random: two seeds draw different origins. With continuous distributions a
 *  coincidence has probability zero, so every ray's emission position must differ; we allow 1 % for safety.
 */
TEST_P(Pipeline_Determinism, DifferentSeedsDifferentRays) {
    const int n         = 500;
    const auto beamline = randomBeamline(randomPointSource(n));
    const auto a        = trace(beamline, GetParam(), {.seed = 1});
    const auto b        = trace(beamline, GetParam(), {.seed = 2});
    const auto ia = indexEvents(a), ib = indexEvents(b);
    int same = 0, compared = 0;
    for (int path = 0; path < n; ++path) {
        const auto ita = ia.find({path, 0}), itb = ib.find({path, 0});
        if (ita == ia.end() || itb == ib.end()) continue;
        ++compared;
        if (a.positionX[ita->second] == b.positionX[itb->second] && a.positionY[ita->second] == b.positionY[itb->second]) ++same;
    }
    EXPECT_EQ(compared, n);
    EXPECT_LE(same, n / 100) << same << " of " << compared << " rays start at the same place with seeds 1 and 2";
}

/**
 *  The seed only feeds random draws. A beamline without any (fixed point source, detectors) must give the same events
 *  for every seed. The rng counter is excluded: it may legitimately depend on the seed.
 */
TEST_P(Pipeline_Determinism, SeedIrrelevantWithoutRandomness) {
    auto source         = pointSource(50);
    source.rayOrigin    = {WeightedValuesDistribution{.values = {0.0}, .weights = std::nullopt}, 0.0, 0.0};  // a one-value distribution is fixed, too
    const auto beamline = Beamline{{source, detector(screenAt({0, 0, 100})), detector(screenAt({0, 0, 300}))}};
    const auto a        = trace(beamline, GetParam(), {.seed = 1});
    const auto b        = trace(beamline, GetParam(), {.seed = 987654321});
    EXPECT_EQ(a.size(), 150);
    EXPECT_EQ(firstDifference(a, b, 0.0, RayAttrMask::RngCtr), "");
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_Determinism, testing::ValuesIn(backends()), backendName);

// ---- backends ----

/**
 *  Every backend traces the same rays: same events, same integers and event types, floating point values within 1e-9
 *  relative to max(1, |value|). The tolerance covers different math libraries and FMA contraction on a gpu, a few ulp
 *  per operation amplified over the about 100 operations of a trace through three objects; it is far below anything
 *  physical. The phase of the electric field amplifies a single ulp far more, see firstDifference. Needs at least two
 *  backends.
 */
TEST(Pipeline_Backends, AllBackendsAgree) {
    const auto types = backends();
    if (types.size() < 2) GTEST_SKIP() << "only one backend with a device here";
    const auto beamline  = randomBeamline(randomPointSource(500));
    const auto reference = trace(beamline, types[0], {.seed = 5});
    for (size_t k = 1; k < types.size(); ++k) {
        const auto rays = trace(beamline, types[k], {.seed = 5});
        EXPECT_EQ(firstDifference(reference, rays, 1e-9), "") << types[0] << " vs " << types[k];
    }
}

/**
 *  The default DeviceConfig picks some backend; whichever it is, its result must agree with the explicit backends
 *  within the tolerance above.
 */
TEST(Pipeline_Backends, DefaultDeviceAgreesWithExplicitBackend) {
    const auto beamline = randomBeamline(randomPointSource(200));
    const auto params   = TraceParams{.seed             = 6,
                                      .traceMode        = TraceModeSequential{},
                                      .objectRecordMask = {true, true, true},
                                      .attrRecordMask   = RayAttrMask::All,
                                      .maxBatchSize     = std::nullopt};
    auto tracer         = Tracer();
    const auto rays     = tracer.trace(beamline, params);
    for (const auto type : backends()) EXPECT_EQ(firstDifference(trace(beamline, type, {.seed = 6}), rays, 1e-9), "") << type;
}
