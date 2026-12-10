#include "rayx/detail/Tracer/Kernel/Sources/PointSource.h"

#include <glm/glm.hpp>
#include <utility>
#include <variant>

#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "rayx/detail/Tracer/Kernel/EventType.h"
#include "rayx/detail/Tracer/Kernel/Sources/Bits.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

namespace {

/// the first index whose prefix weight is not below `value`
ALPAKA_FN_ACC int binary_search(double value, const double* __restrict prefixWeights, int size) {
    int low  = 0;
    int high = size - 1;
    while (low < high) {
        int mid = (low + high) / 2;
        if (prefixWeights[mid] < value)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

ALPAKA_FN_ACC double sampleDistribution(const model_core::UniformDistribution& __restrict dist, Rng& __restrict rng) {
    auto min = dist.center - dist.width / 2.0;
    auto max = dist.center + dist.width / 2.0;
    return rng.nextDouble(min, max);
}

ALPAKA_FN_ACC double sampleDistribution(const model_core::GaussianDistribution& __restrict dist, Rng& __restrict rng) {
    // TODO: implement min/max clamping for GaussianDistribution
    return rng.nextDoubleNormal(dist.mean, dist.standardDeviation);
}

/// one of the values, each equally likely
ALPAKA_FN_ACC double sampleEqualValues(const model_core::WeightedValuesDistribution& __restrict dist, Rng& __restrict rng) {
    return dist.values[rng.nextInt32(0, dist.size - 1)];
}

/// one of the values, each with probability proportional to its weight
ALPAKA_FN_ACC double sampleWeightedValues(const model_core::WeightedValuesDistribution& __restrict dist, Rng& __restrict rng) {
    const auto idx = binary_search(rng.nextDouble() * dist.weightSum, dist.prefixWeights, dist.size);
    return dist.values[idx];
}

/// any value from the first to the last, after the density that is linear between the weighted values
ALPAKA_FN_ACC double sampleSmoothValues(const model_core::WeightedValuesDistribution& __restrict dist, Rng& __restrict rng) {
    // a single value has no segment to spread over
    if (dist.size < 2) return dist.values[0];

    // pick a segment by its area, then a point in it by inverting the distribution function of the linear density
    const auto idx = binary_search(rng.nextDouble() * dist.weightSum, dist.prefixWeights, dist.size - 1);
    const auto w0  = dist.weights[idx];
    const auto w1  = dist.weights[idx + 1];
    const auto u   = rng.nextDouble();

    // the solution of w0 s + (w1 - w0) s^2 / 2 = u (w0 + w1) / 2 for s in [0, 1], rationalized so that it stays exact
    // for w0 == w1, where it is u, and does not cancel when w1 - w0 is small
    const auto denominator = w0 + glm::sqrt(w0 * w0 + (w1 * w1 - w0 * w0) * u);
    const auto s           = denominator > 0.0 ? u * (w0 + w1) / denominator : 0.0;
    return dist.values[idx] + s * (dist.values[idx + 1] - dist.values[idx]);
}

ALPAKA_FN_ACC double sampleDistribution(const model_core::WeightedValuesDistribution& __restrict dist, Rng& __restrict rng) {
    if (!dist.prefixWeights) return sampleEqualValues(dist, rng);
    if (!dist.smooth) return sampleWeightedValues(dist, rng);
    return sampleSmoothValues(dist, rng);
}

/// one sample of `dist`; a plain double is a fixed value and draws no random number
ALPAKA_FN_ACC double sampleDistribution(const model_core::Distribution& __restrict dist, Rng& __restrict rng) {
    static_assert(std::variant_size_v<model_core::Distribution> == 4, "sampleDistribution handles every Distribution alternative");

    if (const auto* d = std::get_if<double>(&dist)) return *d;
    if (const auto* d = std::get_if<model_core::UniformDistribution>(&dist)) return sampleDistribution(*d, rng);
    if (const auto* d = std::get_if<model_core::GaussianDistribution>(&dist)) return sampleDistribution(*d, rng);
    if (const auto* d = std::get_if<model_core::WeightedValuesDistribution>(&dist)) return sampleDistribution(*d, rng);
    RAYX_DETAIL_KERNEL_THROW("invalid distribution type!");
    return 0.0;
}

}  // namespace

ALPAKA_FN_ACC Ray genRay(const int rayPathIndex, const int objectId, const model_core::PointSource& __restrict source, Rng& __restrict rng) {
    // NOTE: changing call order breaks rng determinism
    const auto pos_x   = sampleDistribution(source.rayOrigin[0], rng);
    const auto pos_y   = sampleDistribution(source.rayOrigin[1], rng);
    const auto pos_z   = sampleDistribution(source.rayOrigin[2], rng);
    const auto dir_phi = sampleDistribution(source.rayAngle[0], rng);
    const auto dir_psi = sampleDistribution(source.rayAngle[1], rng);
    const auto energy  = sampleDistribution(source.rayEnergy, rng);

    const auto frame = frameFromAngles(dir_phi, dir_psi);
    const auto dir   = frame[2];
    const auto pos   = glm::dvec3(pos_x, pos_y, pos_z) + source.originShiftAlongDirection * dir;
    const auto pol   = localToGlobalElectricField(LocalElectricField(source.polarization[0], source.polarization[1]), frame);
    return Ray{pos, dir, energy, 0.0, pol, std::move(rng), rayPathIndex, SOURCE_PATH_EVENT_ID, 0, objectId, objectId, EventType::Emitted};
}

}  // namespace rayx::detail::kernel
