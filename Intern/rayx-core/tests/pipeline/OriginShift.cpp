#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <ostream>
#include <string>
#include <vector>

#include "pipeline/PipelineSupport.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::pipeline;

// ---- origin shift ----

class Pipeline_OriginShift : public testing::TestWithParam<DeviceType> {};

/**
 *  model_api.h: originShiftAlongDirection moves each ray's start along its own direction, once origin and direction
 *  are drawn, so with the same seed the shifted trace draws the same rays: emission position = unshifted position +
 *  shift * direction, the same direction, the same energy (to 1e-12 mm, rounding of the addition).
 */
TEST_P(Pipeline_OriginShift, StartMovesAlongDirection) {
    const double shift = -50.0;
    auto source        = randomPointSource(200);
    source.rayAngle    = {UniformDistribution{0.0, 0.2}, UniformDistribution{0.0, 0.2}};  // wide, so that the shift is far from parallel to z
    auto shifted       = source;
    shifted.originShiftAlongDirection = shift;
    const auto plain                  = trace(Beamline{{source, detector(screenAt({0, 0, 1000}))}}, GetParam(), {.seed = 17});
    const auto moved                  = trace(Beamline{{shifted, detector(screenAt({0, 0, 1000}))}}, GetParam(), {.seed = 17});
    const auto ia = indexEvents(plain), ib = indexEvents(moved);
    ASSERT_EQ(ia.size(), ib.size());
    for (int path = 0; path < 200; ++path) {
        const int i = ia.at({path, 0}), j = ib.at({path, 0});
        const auto d        = direction(plain, i);
        const auto expected = position(plain, i) + shift * d;
        const auto got      = position(moved, j);
        for (int k = 0; k < 3; ++k) EXPECT_NEAR(got[k], expected[k], 1e-12 * 50) << "path " << path << ", axis " << k;
        for (int k = 0; k < 3; ++k) EXPECT_EQ(direction(moved, j)[k], d[k]) << "path " << path;
        EXPECT_EQ(moved.energy[j], plain.energy[i]) << "path " << path;
    }
}

/**
 *  model_api.h: rays of different directions all pass through the origin at the same optical path length. So a ray
 *  shifted back by s reaches a downstream detector at the same place as unshifted, along the same line, and its
 *  optical path length there is longer by exactly |s|, the same for every ray whatever its direction (to 1e-9 mm).
 */
TEST_P(Pipeline_OriginShift, AllRaysPassTheOriginAtTheSameOpticalPathLength) {
    const double shift                = -50.0;
    auto source                       = pointSource(200);
    source.rayAngle                   = {UniformDistribution{0.0, 0.2}, UniformDistribution{0.0, 0.2}};
    auto shifted                      = source;
    shifted.originShiftAlongDirection = shift;
    const auto plain                  = trace(Beamline{{source, detector(screenAt({0, 0, 1000}))}}, GetParam(), {.seed = 18});
    const auto moved                  = trace(Beamline{{shifted, detector(screenAt({0, 0, 1000}))}}, GetParam(), {.seed = 18});
    const auto ia = indexEvents(plain), ib = indexEvents(moved);
    for (int path = 0; path < 200; ++path) {
        const int i = ia.at({path, 1}), j = ib.at({path, 1});
        for (int k = 0; k < 3; ++k) EXPECT_NEAR(position(moved, j)[k], position(plain, i)[k], 1e-9) << "path " << path;
        EXPECT_NEAR(moved.opticalPathLength[j] - plain.opticalPathLength[i], -shift, 1e-9) << "path " << path;
    }
}

/**
 *  The same promise for a product source: a fixed origin and several angles, shifted by s, start at s * direction.
 */
TEST_P(Pipeline_OriginShift, ProductSourceStartMovesAlongDirection) {
    const double shift               = -20.0;
    auto source                      = productSource(1);
    source.rayOrigin                 = {0.0, 0.0, 0.0};
    source.rayAngle                  = {ValuesDistribution{.couplingId = std::nullopt, .values = {-0.1, 0.0, 0.1}},
                                        ValuesDistribution{.couplingId = std::nullopt, .values = {-0.05, 0.05}}};
    source.originShiftAlongDirection = shift;
    const auto rays                  = trace(Beamline{{source, detector(screenAt({0, 0, 1000}))}}, GetParam());
    const auto at0                   = eventsAt(rays, 0);
    ASSERT_EQ(at0.size(), 12u);
    for (const int i : at0) {
        const auto expected = shift * direction(rays, i);
        for (int k = 0; k < 3; ++k) EXPECT_NEAR(position(rays, i)[k], expected[k], 1e-12 * 20) << "path " << rays.pathId[i];
    }
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_OriginShift, testing::ValuesIn(backends()), backendName);
