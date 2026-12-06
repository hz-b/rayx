/**
 *  @file
 *  @brief The documented order of a ProductSource's rays: which ray (path_id) gets which combination of values.
 *
 *  The contract (model_api::ProductSource, LinSpaceDistribution, ValuesDistribution):
 *  - a fixed value (a double) is no dimension; every other distribution is one, except that distributions sharing a
 *    couplingId form one dimension, at the place of its first member, stepping with the same index
 *  - dimensions are ordered origin x, y, z, angle phi, psi, energy
 *  - a ray's index is split over the dimensions in that order, the first varying fastest; what remains after the last
 *    dimension is the repetition (numRaysPerCombination), slowest
 *  - LinSpace value i is start + i (end - start) / (numSamples - 1), both ends included; numSamples == 1 gives start
 *  - numRays() is numRaysPerCombination times the size of every dimension
 *  - path_id: in sequential tracing with its single source, the ray's index within the source
 *
 *  Every test here states its dimensions by hand, in the documented order, and decodes each emitted ray's path_id into
 *  value indices with mixed-radix arithmetic. The emission events are in the source's frame; the sources sit at the
 *  identity with originShiftAlongDirection 0, so the event's position is the origin drawn and its direction is
 *  (cos psi sin phi, -sin psi, cos psi cos phi).
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "pipeline/PipelineSupport.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::pipeline;

namespace {

constexpr double EPS = std::numeric_limits<double>::epsilon();

/**
 *  tolerance of a direction component against (cos psi sin phi, -sin psi, cos psi cos phi) evaluated on the host with
 *  std::cos / std::sin. Each component is at most 1 in magnitude and built from two sin/cos calls (glibc < 1 ulp, CUDA
 *  <= 2 ulp each) and one product (0.5 ulp), and possibly a normalization (a few ulp more): at most about 8 ulp of 1
 *  per side, 16 ulp = 3.6e-15 for the difference; 1e-14 rounds that up. The angles here differ by >= 1e-3, so this
 *  cannot mistake one value for another.
 */
constexpr double DIRECTION_TOL = 1e-14;

enum Slot { X = 0, Y = 1, Z = 2, PHI = 3, PSI = 4, ENERGY = 5 };
const char* const SLOT_NAMES[6] = {"x", "y", "z", "phi", "psi", "energy"};

/// one distribution of a dimension: its slot, its values in order, and the tolerance of each value
struct Member {
    Slot slot;
    std::vector<double> values;
    std::vector<double> tols;
};

/// a distribution that passes its values through: compared exactly
Member passThrough(const Slot slot, const std::vector<double>& values) { return {slot, values, std::vector<double>(values.size(), 0.0)}; }

/**
 *  a LinSpaceDistribution's expected values: start + i (end - start) / (numSamples - 1), with start and end exact,
 *  since the doc says both are included. An interior value may be computed by another formula of the same value
 *  (e.g. (1 - t) start + t end, or with FMA): at most 4 roundings of eps / 2 each, of intermediates no larger than
 *  2 max(|start|, |end|), so they differ by at most 4 eps max(|start|, |end|).
 */
Member linSpace(const Slot slot, const double start, const double end, const int numSamples) {
    Member m{slot, {}, {}};
    for (int i = 0; i < numSamples; ++i) {
        if (i == 0) {
            m.values.push_back(start);
            m.tols.push_back(0.0);
        } else if (i == numSamples - 1) {
            m.values.push_back(end);
            m.tols.push_back(0.0);
        } else {
            m.values.push_back(start + i * (end - start) / (numSamples - 1));
            m.tols.push_back(4 * EPS * std::max(std::abs(start), std::abs(end)));
        }
    }
    return m;
}

/// a dimension: one distribution, or a coupled group stepping together
using Dimension = std::vector<Member>;

/// the expected layout of a product source's rays, written down by hand from the documented order
struct Layout {
    std::array<double, 6> fixed{};  ///< the value of every slot that is in no dimension
    std::vector<Dimension> dimensions;
    int perCombination = 1;

    int combinations() const {
        int c = 1;
        for (const auto& d : dimensions) c *= static_cast<int>(d.front().values.size());
        return c;
    }
    int numRays() const { return perCombination * combinations(); }
};

struct Expected {
    std::array<double, 6> values;
    std::array<double, 6> tols;
};

/// the values of ray `pathId`: its index split over the dimensions in order, the first varying fastest
Expected expectedOf(const Layout& layout, const int pathId) {
    Expected e{layout.fixed, {}};
    int rest = pathId;
    for (const auto& dimension : layout.dimensions) {
        const int size  = static_cast<int>(dimension.front().values.size());
        const int index = rest % size;
        rest /= size;
        for (const auto& m : dimension) {
            e.values[m.slot] = m.values[index];
            e.tols[m.slot]   = m.tols[index];
        }
    }
    return e;
}

ProductSource productSourceAt(const int perCombination) {
    ProductSource source{};
    source.globalTransform           = glm::dmat4(1.0);
    source.numRaysPerCombination     = perCombination;
    source.originShiftAlongDirection = 0.0;
    source.rayOrigin                 = {0.0, 0.0, 0.0};
    source.rayAngle                  = {0.0, 0.0};
    source.rayEnergy                 = 100.0;
    source.polarization              = horizontalPolarization();
    return source;
}

Rays traceAlone(const ProductSource& source, const DeviceType device, const std::optional<int> maxBatchSize = std::nullopt) {
    return trace(Beamline{{source, detector(screenAt({0, 0, 100}))}}, device, {.maxBatchSize = maxBatchSize});
}

bool within(const double recorded, const double expected, const double tol) { return recorded == expected || std::abs(recorded - expected) <= tol; }

/**
 *  "" if every path id 0 .. numRays - 1 has exactly one emission event at object 0 with the values `layout` gives it,
 *  else the number of mismatching rays and the first five, expected vs recorded.
 */
std::string orderMismatches(const Rays& rays, const Layout& layout) {
    std::ostringstream os;
    os.precision(17);
    const int n = layout.numRays();
    std::vector<int> count(n, 0);
    int mismatches = 0;
    for (const int i : eventsAt(rays, 0)) {
        const int p = rays.pathId[i];
        if (p < 0 || p >= n) {
            os << "path_id " << p << " outside 0 .. " << n - 1 << "\n";
            ++mismatches;
            continue;
        }
        ++count[p];
        const auto e = expectedOf(layout, p);
        const std::array<double, 3> pos{rays.positionX[i], rays.positionY[i], rays.positionZ[i]};
        const std::array<double, 3> dir{rays.directionX[i], rays.directionY[i], rays.directionZ[i]};
        const double phi = e.values[PHI], psi = e.values[PSI];
        const std::array<double, 3> expDir{std::cos(psi) * std::sin(phi), -std::sin(psi), std::cos(psi) * std::cos(phi)};
        bool ok = rays.eventType[i] == EventType::Emitted && rays.pathEventId[i] == 0;
        for (int k = 0; k < 3; ++k) ok = ok && within(pos[k], e.values[k], e.tols[k]) && within(dir[k], expDir[k], DIRECTION_TOL);
        ok = ok && within(rays.energy[i], e.values[ENERGY], e.tols[ENERGY]);
        if (!ok && ++mismatches <= 5) {
            os << "path_id " << p << ": expected";
            for (int k = 0; k < 6; ++k) os << " " << SLOT_NAMES[k] << " " << e.values[k];
            os << " (direction " << expDir[0] << ", " << expDir[1] << ", " << expDir[2] << ")\n    recorded position " << pos[0] << ", "
               << pos[1] << ", " << pos[2] << ", direction " << dir[0] << ", " << dir[1] << ", " << dir[2] << ", energy " << rays.energy[i]
               << "\n";
        }
    }
    for (int p = 0; p < n; ++p)
        if (count[p] != 1) {
            os << "path_id " << p << " has " << count[p] << " emission events\n";
            ++mismatches;
        }
    if (mismatches == 0) return "";
    return std::to_string(mismatches) + " mismatching rays of " + std::to_string(n) + ":\n" + os.str();
}

/**
 *  the RAY-UI matrix source of the model_api.h example, smaller: x couples with phi (couplingId 5), y with psi
 *  (couplingId 2), z and energy are dimensions of their own. The ids are deliberately not in the order of the groups'
 *  places: the doc orders by place, the id is only a label. Dimensions: {x, phi} 4, {y, psi} 3, z 2, energy 2.
 */
std::pair<ProductSource, Layout> matrixSource(const int perCombination) {
    const std::vector<double> ys{-0.2, 0.0, 0.2}, psis{-5e-3, 0.0, 5e-3}, zs{0.0, 1.0}, energies{8000.0, 9000.0};
    auto source      = productSourceAt(perCombination);
    source.rayOrigin = {LinSpaceDistribution{.couplingId = 5, .start = -1.0, .end = 1.0, .numSamples = 4}, ValuesDistribution{.couplingId = 2, .values = ys},
                        ValuesDistribution{.couplingId = std::nullopt, .values = zs}};
    source.rayAngle  = {LinSpaceDistribution{.couplingId = 5, .start = -0.01, .end = 0.01, .numSamples = 4}, ValuesDistribution{.couplingId = 2, .values = psis}};
    source.rayEnergy = ValuesDistribution{.couplingId = std::nullopt, .values = energies};

    Layout layout;
    layout.perCombination = perCombination;
    layout.dimensions     = {{linSpace(X, -1.0, 1.0, 4), linSpace(PHI, -0.01, 0.01, 4)},
                             {passThrough(Y, ys), passThrough(PSI, psis)},
                             {passThrough(Z, zs)},
                             {passThrough(ENERGY, energies)}};
    return {source, layout};
}

}  // namespace

class Pipeline_ProductSource : public testing::TestWithParam<DeviceType> {};

/**
 *  Three independent dimensions of different sizes, x (LinSpace -1 .. 1, 3), psi (2 values), energy (4 values), and
 *  fixed values between them (y, z, phi), which are no dimensions: x varies fastest, then psi, then energy, then the
 *  repetition. 2 * 3 * 2 * 4 = 48 rays.
 */
TEST_P(Pipeline_ProductSource, RayIndexSplitsOverDimensionsFirstFastest) {
    const std::vector<double> psis{-1e-3, 3e-3}, energies{90.0, 100.0, 110.0, 120.0};
    auto source      = productSourceAt(2);
    source.rayOrigin = {LinSpaceDistribution{.couplingId = std::nullopt, .start = -1.0, .end = 1.0, .numSamples = 3}, 0.25, -0.5};
    source.rayAngle  = {2e-3, ValuesDistribution{.couplingId = std::nullopt, .values = psis}};
    source.rayEnergy = ValuesDistribution{.couplingId = std::nullopt, .values = energies};

    Layout layout;
    layout.perCombination = 2;
    layout.fixed          = {0.0, 0.25, -0.5, 2e-3, 0.0, 0.0};
    layout.dimensions     = {{linSpace(X, -1.0, 1.0, 3)}, {passThrough(PSI, psis)}, {passThrough(ENERGY, energies)}};

    EXPECT_EQ(source.numRays(), 48);
    ASSERT_EQ(layout.numRays(), 48);
    EXPECT_EQ(orderMismatches(traceAlone(source, GetParam()), layout), "");
}

/**
 *  Coupled distributions step together and form one dimension at the place of their first member: x with phi, y with
 *  psi, as in the RAY-UI matrix source; z and energy (couplingId nullopt) are dimensions of their own.
 *  numRays = 2 * 4 * 3 * 2 * 2 = 96, not the 2 * 4 * 3 * 2 * 4 * 3 * 2 of uncoupled distributions.
 */
TEST_P(Pipeline_ProductSource, CoupledDistributionsStepTogether) {
    const auto [source, layout] = matrixSource(2);
    EXPECT_EQ(source.numRays(), 96);
    ASSERT_EQ(layout.numRays(), 96);
    EXPECT_EQ(orderMismatches(traceAlone(source, GetParam()), layout), "");
}

/**
 *  A coupled group sits at its first member's place, also when the other member comes later. Energy coupled with
 *  origin z: the group is the second dimension (z's place), before psi -- placed at energy's it would come after psi,
 *  and with sizes x 2, {z, energy} 3, psi 4 that changes the value of every ray past the first few.
 */
TEST_P(Pipeline_ProductSource, CoupledGroupAtFirstMemberEnergyWithZ) {
    const std::vector<double> xs{-0.5, 0.5}, zs{0.0, 1.0, 2.0}, psis{-2e-3, -1e-3, 1e-3, 2e-3}, energies{100.0, 200.0, 300.0};
    auto source      = productSourceAt(1);
    source.rayOrigin = {ValuesDistribution{.couplingId = std::nullopt, .values = xs}, 0.0, ValuesDistribution{.couplingId = 0, .values = zs}};
    source.rayAngle  = {0.0, ValuesDistribution{.couplingId = std::nullopt, .values = psis}};
    source.rayEnergy = ValuesDistribution{.couplingId = 0, .values = energies};

    Layout layout;
    layout.dimensions = {{passThrough(X, xs)}, {passThrough(Z, zs), passThrough(ENERGY, energies)}, {passThrough(PSI, psis)}};

    EXPECT_EQ(source.numRays(), 24);
    EXPECT_EQ(orderMismatches(traceAlone(source, GetParam()), layout), "");
}

/**
 *  The same with the group's first member first of all: psi coupled with origin x is the first dimension, before y and
 *  energy -- at psi's place it would come after y. Sizes {x, psi} 3, y 2, energy 4.
 */
TEST_P(Pipeline_ProductSource, CoupledGroupAtFirstMemberPsiWithX) {
    const std::vector<double> xs{-0.5, 0.0, 0.5}, ys{-0.1, 0.1}, psis{-1e-3, 0.0, 1e-3}, energies{100.0, 110.0, 120.0, 130.0};
    auto source      = productSourceAt(1);
    source.rayOrigin = {ValuesDistribution{.couplingId = 1, .values = xs}, ValuesDistribution{.couplingId = std::nullopt, .values = ys}, 0.0};
    source.rayAngle  = {0.0, ValuesDistribution{.couplingId = 1, .values = psis}};
    source.rayEnergy = ValuesDistribution{.couplingId = std::nullopt, .values = energies};

    Layout layout;
    layout.dimensions = {{passThrough(X, xs), passThrough(PSI, psis)}, {passThrough(Y, ys)}, {passThrough(ENERGY, energies)}};

    EXPECT_EQ(source.numRays(), 24);
    EXPECT_EQ(orderMismatches(traceAlone(source, GetParam()), layout), "");
}

/**
 *  The repetition varies slowest, and this is checked without decoding the dimensions: with C combinations and
 *  numRaysPerCombination 3, rays k, k + C and k + 2 C have identical emission events (no randomness, so bit equal),
 *  and rays 0 .. C - 1 are C different combinations.
 */
TEST_P(Pipeline_ProductSource, RepetitionVariesSlowest) {
    const auto source = productSource(3);  // x 3, psi 2, energy 2 values
    const int C       = 12;
    ASSERT_EQ(source.numRays(), 3 * C);
    const auto rays = traceAlone(source, GetParam());

    std::vector<int> emission(3 * C, -1);
    for (const int i : eventsAt(rays, 0)) {
        ASSERT_GE(rays.pathId[i], 0);
        ASSERT_LT(rays.pathId[i], 3 * C);
        emission[rays.pathId[i]] = i;
    }
    for (const int i : emission) ASSERT_NE(i, -1);

    using Row     = std::tuple<double, double, double, double, double, double, double>;
    const auto row = [&](const int i) {
        return Row{rays.positionX[i], rays.positionY[i], rays.positionZ[i], rays.directionX[i], rays.directionY[i], rays.directionZ[i], rays.energy[i]};
    };
    std::set<Row> first;
    for (int k = 0; k < C; ++k) {
        first.insert(row(emission[k]));
        for (const int r : {1, 2}) EXPECT_EQ(row(emission[k]), row(emission[k + r * C])) << "ray " << k << " vs ray " << k + r * C;
    }
    EXPECT_EQ(static_cast<int>(first.size()), C) << "the first C rays repeat a combination";
}

/**
 *  LinSpace edge cases: x runs backwards (start 0.3, end -0.7, 6 samples), y has numSamples 1 and gives only its start
 *  (0.37, the end 5.0 is never used) and adds no factor beyond 1 to numRays, energy runs backwards too (250.3 to
 *  120.7, 5 samples). Both ends come out exactly as given; the interior within the LinSpace round-off (see linSpace).
 *  numRays = 2 * 6 * 1 * 5 = 60.
 */
TEST_P(Pipeline_ProductSource, LinSpaceEdgeCases) {
    auto source      = productSourceAt(2);
    source.rayOrigin = {LinSpaceDistribution{.couplingId = std::nullopt, .start = 0.3, .end = -0.7, .numSamples = 6},
                        LinSpaceDistribution{.couplingId = std::nullopt, .start = 0.37, .end = 5.0, .numSamples = 1}, 0.0};
    source.rayEnergy = LinSpaceDistribution{.couplingId = std::nullopt, .start = 250.3, .end = 120.7, .numSamples = 5};

    Layout layout;
    layout.perCombination = 2;
    layout.dimensions     = {{linSpace(X, 0.3, -0.7, 6)}, {linSpace(Y, 0.37, 5.0, 1)}, {linSpace(ENERGY, 250.3, 120.7, 5)}};
    ASSERT_EQ(layout.dimensions[1].front().values, std::vector<double>{0.37});

    EXPECT_EQ(source.numRays(), 60);
    ASSERT_EQ(layout.numRays(), 60);
    EXPECT_EQ(orderMismatches(traceAlone(source, GetParam()), layout), "");
}

/**
 *  The path_id -> values mapping does not depend on batching: the matrix source's 96 rays in batches of 5 (the last
 *  one partial) follow the documented order as the unbatched trace does, and both give identical events.
 */
TEST_P(Pipeline_ProductSource, OrderIndependentOfBatching) {
    const auto [source, layout] = matrixSource(2);
    const auto unbatched        = traceAlone(source, GetParam());
    const auto batched          = traceAlone(source, GetParam(), 5);
    EXPECT_EQ(orderMismatches(unbatched, layout), "");
    EXPECT_EQ(orderMismatches(batched, layout), "");
    EXPECT_EQ(firstDifference(unbatched, batched), "");
}

INSTANTIATE_TEST_SUITE_P(, Pipeline_ProductSource, testing::ValuesIn(backends()), backendName);
