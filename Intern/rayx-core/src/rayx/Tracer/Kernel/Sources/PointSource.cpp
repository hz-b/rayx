#include "rayx/Tracer/Kernel/Sources/PointSource.h"

#include <glm.hpp>
#include <utility>
#include <variant>

#include "rayx/Tracer/Kernel/ElectricField.h"
#include "rayx/Tracer/Kernel/EventType.h"
#include "rayx/Tracer/Kernel/Throw.h"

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

ALPAKA_FN_ACC double genDistribution(const model_core::UniformDistribution& __restrict dist, Rng& __restrict rng) {
    auto min = dist.center - dist.width / 2.0;
    auto max = dist.center + dist.width / 2.0;
    return rng.nextDouble(min, max);
}

ALPAKA_FN_ACC double genDistribution(const model_core::GaussianDistribution& __restrict dist, Rng& __restrict rng) {
    // TODO: implement min/max clamping for GaussianDistribution
    return rng.nextDoubleNormal(dist.mean, dist.standardDeviation);
}

ALPAKA_FN_ACC double genDistribution(const model_core::ValuesDistribution& __restrict dist, Rng& __restrict rng) {
    // TODO: implement optional smooth (linear interpolation)
    auto idx = binary_search(rng.nextDouble() * dist.weightSum, dist.prefixWeights, dist.size);
    return dist.values[idx];
}

/**
 *  The direction a ray leaves at, given its horizontal angle `phi` and vertical angle `psi` away from the main ray
 *  (0, 0, 1). This is the convention the sources have always used; SphericalCoords in Kernel/Elements swaps y and z
 *  relative to it, so it must not be used here.
 */
ALPAKA_FN_ACC glm::dvec3 directionFromAngles(const double phi, const double psi) {
    return glm::dvec3(glm::cos(psi) * glm::sin(phi), -glm::sin(psi), glm::cos(psi) * glm::cos(phi));
}

}  // namespace

ALPAKA_FN_ACC double genDistribution(const model_core::Distribution& __restrict dist, Rng& __restrict rng) {
    if (const auto* d = std::get_if<double>(&dist)) return *d;
    if (const auto* d = std::get_if<model_core::UniformDistribution>(&dist)) return genDistribution(*d, rng);
    if (const auto* d = std::get_if<model_core::GaussianDistribution>(&dist)) return genDistribution(*d, rng);
    if (const auto* d = std::get_if<model_core::ValuesDistribution>(&dist)) return genDistribution(*d, rng);
    RAYX_DETAIL_KERNEL_THROW("invalid distribution type!");
    return 0.0;
}

ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::PointSource& __restrict source, Rng& __restrict rng) {
    auto pos_x   = genDistribution(source.rayOrigin[0], rng);
    auto pos_y   = genDistribution(source.rayOrigin[1], rng);
    auto pos_z   = genDistribution(source.rayOrigin[2], rng);
    auto pos     = glm::dvec3(pos_x, pos_y, pos_z);
    auto dir_phi = genDistribution(source.rayAngle[0], rng);
    auto dir_psi = genDistribution(source.rayAngle[1], rng);
    auto dir     = directionFromAngles(dir_phi, dir_psi);
    // the local field lies in the plane perpendicular to the direction, so it is rotated along with it
    auto pol    = localToGlobalElectricFieldWithBaseConvention(LocalElectricField(source.polarization[0], source.polarization[1]), dir);
    auto energy = genDistribution(source.photonEnergy, rng);
    // path_event_id starts at -1: the trace kernel increments it before storing the emitted event, which is event 0
    return Ray{pos, dir, energy, 0.0, pol, std::move(rng), rayPathIndex, -1, 0, objectId, objectId, EventType::Emitted};
}

ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::Source& __restrict source, Rng& __restrict rng) {
    static_assert(std::variant_size_v<model_core::Source> == 4, "genRay handles every Source alternative");

    if (const auto* s = std::get_if<model_core::PointSource>(&source)) return genRay(rayPathIndex, objectId, *s, rng);

    // unreachable: model lowering refuses every other source type
    RAYX_DETAIL_KERNEL_THROW("ray generation for this source type is not implemented");
    return Ray{};
}

}  // namespace rayx::detail::kernel
