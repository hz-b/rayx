/**
 *  @file
 *  @brief Invalid input must be rejected with InvalidInputError, never crash or give a silently wrong result.
 *
 *  These are the specification for the validation layer, which does not exist yet. Until it does, the rules are
 *  documented in model_api.h and Tracer.h, and keeping to them is the user's responsibility. The whole file is
 *  disabled and not compiled until then; its ctest entry stays disabled as well.
 */

#if 0  // enable together with the validation layer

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

Beamline simple() { return Beamline{{pointSource(10), detector(screenAt({0, 0, 100}))}}; }

/// source, detector, with the source's energy distribution replaced
Beamline withEnergy(const Distribution& energy) {
    auto source      = pointSource(10);
    source.rayEnergy = energy;
    return Beamline{{source, detector(screenAt({0, 0, 100}))}};
}

WeightedValuesDistribution weighted(std::vector<double> values, std::vector<double> weights, const bool smooth) {
    return WeightedValuesDistribution{.values  = std::move(values),
                                      .weights = WeightedValuesDistribution::Weighted{.weights = std::move(weights), .smooth = smooth}};
}

/**
 *  The material tables span different energies. Data/nff holds f1 and f2 up to 30 keV for every element, and f1 from
 *  29.3 eV for most of them, but already from 0.5 eV for Mg. So Mg and Au share 29.3 eV to 30 keV, and 10 eV lies in
 *  Mg's range but not in Au's.
 */
constexpr double BELOW_ALL_BUT_MG = 10.0;   ///< eV, in Mg's range, below Au's, Si's, Be's and O's
constexpr double ABOVE_ALL        = 1.0e5;  ///< eV, above every table

CoatingLayer layer(const Material& material) { return CoatingLayer{.material = material, .thickness = 30.0}; }

SurfaceElement mirror(const Material& substrate, Coating coating = {}) {
    return surface(mirrorAt({0, 0, 100}, 0.1), MirrorBehavior{.substrate = substrate, .coating = std::move(coating)});
}

SurfaceElement foil(const Material& substrate, Coating coating = {}) {
    return surface(screenAt({0, 0, 200}), FoilBehavior{.substrate = substrate, .substrateThickness = 100.0, .coating = std::move(coating)});
}

/// source with the given energy distribution, then the given elements
Beamline withEnergyThrough(const Distribution& energy, std::vector<SurfaceElement> elements) {
    auto source      = pointSource(10);
    source.rayEnergy = energy;
    auto beamline    = Beamline{{source}};
    for (auto& element : elements) beamline.objects.push_back(std::move(element));
    return beamline;
}

std::vector<InvalidCase> documentedCases() {
    return {
        // documented in model_api.h: one weight per value
        {"WeightedValuesSizeMismatch", [] { return withEnergy(weighted({90, 100, 110}, {1, 1}, false)); }, {}},
        {"SmoothWeightedValuesSizeMismatch", [] { return withEnergy(weighted({90, 100, 110}, {1, 1, 1, 1}, true)); }, {}},
        // documented in model_api.h: a smooth distribution's values must be sorted ascending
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

        // a material's refractive index is only known within the energy range of its table. the mean of the source's
        // energy distribution must lie within the range every material of the beamline shares: every layer and the
        // substrate of every mirror and foil, and for a compound the range its elements share.
        {"MirrorSubstrateBelowRange", [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(materials::bulk::Si)}); }, {}},
        {"MirrorCoatingAboveRange", [] { return withEnergyThrough(ABOVE_ALL, {mirror(materials::bulk::Si, {layer(materials::thin::Au)})}); }, {}},
        // inside the substrate's range, outside the coating's
        {"MirrorCoatingOutsideSubstrateInside",
         [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(materials::bulk::Mg, {layer(materials::thin::Au)})}); },
         {}},
        // inside the coating's range, outside the substrate's
        {"MirrorSubstrateOutsideCoatingInside",
         [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(materials::bulk::Au, {layer(materials::thin::Mg)})}); },
         {}},
        // the top layer is in range, a layer further down is not
        {"MirrorLowerLayerOutside",
         [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(materials::bulk::Mg, {layer(materials::thin::Mg), layer(materials::thin::Au)})}); },
         {}},
        {"FoilSubstrateAboveRange", [] { return withEnergyThrough(ABOVE_ALL, {foil(materials::bulk::Be)}); }, {}},
        {"FoilCoatingOutsideSubstrateInside",
         [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {foil(materials::bulk::Mg, {layer(materials::thin::Au)})}); },
         {}},
        // the first element is in range, the second is not
        {"SecondElementOutsideRange",
         [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(materials::bulk::Mg), foil(materials::bulk::Au)}); },
         {}},
        // MgO: in Mg's range, outside O's, so outside the range the compound's elements share
        {"CompoundOutsideSharedRange", [] { return withEnergyThrough(BELOW_ALL_BUT_MG, {mirror(Material{"MgO", 3.58})}); }, {}},
        // the rule is about the mean, for every kind of distribution
        {"GaussianMeanAboveRange", [] { return withEnergyThrough(GaussianDistribution{ABOVE_ALL, 10.0}, {mirror(materials::bulk::Au)}); }, {}},
        {"UniformCenterAboveRange", [] { return withEnergyThrough(UniformDistribution{ABOVE_ALL, 10.0}, {mirror(materials::bulk::Au)}); }, {}},
        // 100 eV is in range, but the mean of the two, about 500 keV, is not
        {"WeightedValuesMeanAboveRange",
         [] { return withEnergyThrough(weighted({100.0, 1.0e6}, {1, 1}, false), {mirror(materials::bulk::Au)}); },
         {}},
    };
}

/// the cases whose rules are documented in Tracer.h, on TraceParams
std::vector<InvalidCase> traceParamsCases() {
    return {
        // documented in Tracer.h: the object record mask has exactly one entry per object
        {"ObjectRecordMaskTooShort", simple, {.objectRecordMask = {true}}},
        {"ObjectRecordMaskTooLong", simple, {.objectRecordMask = {true, true, true}}},
        // documented in Tracer.h: a batch holds at least one ray
        {"MaxBatchSizeZero", simple, {.maxBatchSize = 0}},
        {"MaxBatchSizeNegative", simple, {.maxBatchSize = -5}},
    };
}

}  // namespace

class Validation_InvalidInput : public testing::TestWithParam<InvalidCase> {};

/**
 *  Invalid input is the caller's fault and is reported as rayx::InvalidInputError (Io/Error.h), never as a crash, a
 *  silently wrong result, or an InternalError. The cases are listed with where their invalidity is documented.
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

namespace {

std::vector<InvalidCase> invalidCases() {
    auto cases = documentedCases();
    for (auto& c : traceParamsCases()) cases.push_back(std::move(c));
    return cases;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(, Validation_InvalidInput, testing::ValuesIn(invalidCases()), [](const auto& info) { return std::string(info.param.name); });

#endif
