/**
 *  @file
 *  @brief Invalid input must be rejected with InvalidInputError, never crash or give a silently wrong result.
 *
 *  These are the specification for the validation layer, which does not exist yet (see other/validate_plan.md). The
 *  ctest entry for this layer is registered but disabled until it does; run them with --gtest_filter=Validation_*.
 */

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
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

namespace {

struct InvalidCase {
    const char* name;
    std::function<Beamline()> beamline;
    TraceOptions options;
};

void PrintTo(const InvalidCase& c, std::ostream* os) { *os << c.name; }

/// how a trace in a child process ended
enum Outcome { Rejected = 10, Accepted = 11, OtherException = 12 };

/// source, detector, with the source's energy distribution replaced
Beamline withEnergy(const Distribution& energy) {
    auto source      = pointSource(10);
    source.rayEnergy = energy;
    return Beamline{{source, detector(screenAt({0, 0, 100}))}};
}

WeightedValuesDistribution weighted(std::vector<double> values, std::vector<double> weights, const bool smooth) {
    return WeightedValuesDistribution{.values  = std::move(values),
                                      .weights = WeightedValuesDistribution::Weights{.values = std::move(weights), .smooth = smooth}};
}

Beamline simple() { return Beamline{{pointSource(10), detector(screenAt({0, 0, 100}))}}; }

std::vector<InvalidCase> invalidCases() {
    return {
        // documented in model_ir.h: one weight per value
        {"WeightedValuesSizeMismatch", [] { return withEnergy(weighted({90, 100, 110}, {1, 1}, false)); }, {}},
        {"SmoothWeightedValuesSizeMismatch", [] { return withEnergy(weighted({90, 100, 110}, {1, 1, 1, 1}, true)); }, {}},
        // documented in model_ir.h: a smooth distribution's values must be sorted ascending
        {"SmoothWeightedValuesUnsorted", [] { return withEnergy(weighted({100, 90, 110}, {1, 1, 1}, true)); }, {}},
        // assumed: weights are probabilities up to a factor, so a negative one, or all zero, or no values, are invalid
        {"WeightedValuesNegativeWeight", [] { return withEnergy(weighted({90, 100}, {1, -1}, false)); }, {}},
        {"WeightedValuesAllWeightsZero", [] { return withEnergy(weighted({90, 100}, {0, 0}, false)); }, {}},
        {"WeightedValuesEmpty", [] { return withEnergy(weighted({}, {}, false)); }, {}},
        // assumed: a values distribution without values has nothing to draw
        {"ValuesEmpty", [] { return withEnergy(WeightedValuesDistribution{.values = {}, .weights = std::nullopt}); }, {}},
        // assumed: a standard deviation and a width are not negative
        {"GaussianNegativeStandardDeviation", [] { return withEnergy(GaussianDistribution{100, -1}); }, {}},
        {"UniformNegativeWidth", [] { return withEnergy(UniformDistribution{100, -1}); }, {}},
        // assumed: a ray count is not negative
        {"NegativeNumRays", [] { return Beamline{{pointSource(-1), detector(screenAt({0, 0, 100}))}}; }, {}},
        // Tracer.h: sequential tracing requires one source at index 0 and no other sources
        {"SequentialWithoutSourceFirst", [] { return Beamline{{detector(screenAt({0, 0, 100})), pointSource(10)}}; }, {}},
        {"SequentialWithTwoSources", [] { return Beamline{{pointSource(10), pointSource(10), detector(screenAt({0, 0, 100}))}}; }, {}},
        {"EmptyBeamline", [] { return Beamline{}; }, {.objectRecordMask = {}}},
        // assumed: the object record mask has one entry per object
        {"ObjectRecordMaskTooShort", simple, {.objectRecordMask = {true}}},
        {"ObjectRecordMaskTooLong", simple, {.objectRecordMask = {true, true, true}}},
        // assumed: a batch holds at least one ray
        {"MaxBatchSizeZero", simple, {.maxBatchSize = 0}},
        {"MaxBatchSizeNegative", simple, {.maxBatchSize = -5}},
    };
}

}  // namespace

class Validation_InvalidInput : public testing::TestWithParam<InvalidCase> {};

/**
 *  Invalid input is the caller's fault and is reported as rayx::InvalidInputError (Io/Error.h), never as a crash, a
 *  silently wrong result, or an InternalError. The cases are listed with where their invalidity is documented or
 *  why it is assumed. An EmptyBeamline uses an empty record mask, so that only the beamline is at fault.
 */
TEST_P(Validation_InvalidInput, IsRejected) {
    const auto& c     = GetParam();
    const auto device = backends().front();
    // the trace runs in a child process, so that a crash on invalid input fails this case instead of taking the whole
    // test binary down. exit code 0 means the input was rejected with InvalidInputError.
    const auto traceAndClassify = [&] {
        try {
            const auto rays = trace(c.beamline(), device, c.options);
            fprintf(stderr, "%s: accepted, %d events\n", c.name, rays.size());
            std::exit(Accepted);
        } catch (const InvalidInputError&) { std::exit(Rejected); } catch (const std::exception& e) {
            fprintf(stderr, "%s: threw something else than InvalidInputError: %s\n", c.name, e.what());
            std::exit(OtherException);
        }
    };
    EXPECT_EXIT(traceAndClassify(), testing::ExitedWithCode(Rejected), "");
}

INSTANTIATE_TEST_SUITE_P(, Validation_InvalidInput, testing::ValuesIn(invalidCases()), [](const auto& info) { return std::string(info.param.name); });
