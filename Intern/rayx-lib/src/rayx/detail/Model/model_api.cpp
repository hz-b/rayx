#include "rayx/detail/Model/model_api.h"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

#include "rayx/detail/Misc.h"
#include "rayx/detail/Model/model_api_to_ir.h"

namespace rayx::detail {

namespace {

bool isFixed(const model_api::Distribution& dist) {
    return std::visit(overload{
                          [](double) { return true; },
                          [](const model_api::UniformDistribution& d) { return d.width == 0; },
                          [](const model_api::GaussianDistribution& d) { return d.standardDeviation == 0; },
                          [](const model_api::WeightedValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

bool isFixed(const model_api::ProductDistribution& dist) {
    return std::visit(overload{
                          [](double) { return true; },
                          [](const model_api::ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                          [](const model_api::LinSpaceDistribution& d) { return d.numSamples == 1 || d.from == d.to; },
                      },
                      dist);
}

/// coherent: a point or a plane wave, i.e. fixed transverse origin or fixed angles, and fixed depth and energy
template <typename D>
bool isCoherent(const std::array<D, 3>& origin, const std::array<D, 2>& angle, const D& energy) {
    const bool transverseOriginFixed = isFixed(origin[0]) && isFixed(origin[1]);
    const bool angleFixed            = isFixed(angle[0]) && isFixed(angle[1]);
    return (transverseOriginFixed || angleFixed) && isFixed(origin[2]) && isFixed(energy);
}

int distributionSize(const model_api::ProductDistribution& dist) {
    return std::visit(overload{
                          [](double) { return 1; },
                          [](const model_api::ValuesDistribution& d) { return static_cast<int>(d.values.size()); },
                          [](const model_api::LinSpaceDistribution& d) { return d.numSamples; },
                      },
                      dist);
}

std::optional<int> couplingId(const model_api::ProductDistribution& dist) {
    return std::visit(overload{
                          [](double) -> std::optional<int> { return std::nullopt; },
                          [](const model_api::ValuesDistribution& d) -> std::optional<int> { return d.couplingId; },
                          [](const model_api::LinSpaceDistribution& d) -> std::optional<int> { return d.couplingId; },
                      },
                      dist);
}

/**
 *  the number of combinations of the distributions' values: the product of their sizes, where distributions sharing a
 *  couplingId count once, as they step together. A fixed value has size 1.
 */
int numRays(const std::array<const model_api::ProductDistribution*, 6>& dists) {
    int result = 1;
    std::set<int> visitedCouplingIds;

    // an uncoupled distribution is a dimension of its own; of a coupled group only the first member counts
    auto shouldMultiplyByDistributionSize = [&](const std::optional<int>& id) -> bool {
        if (!id) return true;
        return visitedCouplingIds.insert(*id).second;
    };

    for (const auto* dist : dists)
        if (shouldMultiplyByDistributionSize(couplingId(*dist))) result *= distributionSize(*dist);

    return result;
}

/// the distributions of `source`, in the order origin x, y, z, angle phi, psi, energy
std::array<const model_api::ProductDistribution*, 6> distributions(const model_api::ProductSource& source) {
    return {&source.rayOrigin[0], &source.rayOrigin[1], &source.rayOrigin[2], &source.rayAngle[0], &source.rayAngle[1], &source.rayEnergy};
}

}  // namespace

ProductDimensions productDimensions(const model_api::ProductSource& source) {
    const auto dists = distributions(source);
    ProductDimensions result;

    // a fixed value is a dimension of size 1, which changes neither the order nor the number of rays
    for (size_t i = 0; i < dists.size(); ++i) {
        result.dimensionOf[i] = -1;

        // coupled to an earlier distribution: its dimension; otherwise a new one
        const auto id = couplingId(*dists[i]);
        for (size_t j = 0; j < i && id && result.dimensionOf[i] < 0; ++j)
            if (couplingId(*dists[j]) == id) result.dimensionOf[i] = result.dimensionOf[j];
        if (result.dimensionOf[i] >= 0) continue;

        result.dimensionOf[i] = static_cast<int>(result.sizes.size());
        result.sizes.push_back(distributionSize(*dists[i]));
    }
    return result;
}

}  // namespace rayx::detail

namespace rayx::model_api {

bool PointSource::isCoherent() const { return detail::isCoherent(rayOrigin, rayAngle, rayEnergy); }

int ProductSource::numRays() const { return numRaysPerCombination * detail::numRays(detail::distributions(*this)); }

bool ProductSource::isCoherent() const { return detail::isCoherent(rayOrigin, rayAngle, rayEnergy); }

}  // namespace rayx::model_api
