#include "rayx/detail/Tracer/Kernel/Sources/ProductSource.h"

#include <glm/glm.hpp>
#include <utility>
#include <variant>

#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "rayx/detail/Tracer/Kernel/EventType.h"
#include "rayx/detail/Tracer/Kernel/Sources/Bits.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

namespace {

/// this distribution's value index: digit (sourceRayIndex / stride) % size of the ray's index within the source
ALPAKA_FN_ACC int valueIndex(const int sourceRayIndex, const int stride, const int size) { return (sourceRayIndex / stride) % size; }

ALPAKA_FN_ACC double sampleDistribution(const model_core::ValuesDistribution& __restrict dist, const int sourceRayIndex) {
    return dist.values[valueIndex(sourceRayIndex, dist.stride, dist.size)];
}

/// value number i of numSamples values evenly spaced from `from` to `to`, both included
ALPAKA_FN_ACC double sampleDistribution(const model_core::LinSpaceDistribution& __restrict dist, const int sourceRayIndex) {
    const auto i = valueIndex(sourceRayIndex, dist.stride, dist.numSamples);
    // from + i step can miss `to` by round-off, so the last value is taken as given
    return i == dist.numSamples - 1 ? dist.to : dist.from + i * dist.step;
}

/// the value of `dist` for the ray `sourceRayIndex` of the source; a plain double is a fixed value
ALPAKA_FN_ACC double sampleDistribution(const model_core::ProductDistribution& __restrict dist, const int sourceRayIndex) {
    static_assert(std::variant_size_v<model_core::ProductDistribution> == 3, "sampleDistribution handles every ProductDistribution alternative");

    if (const auto* d = std::get_if<double>(&dist)) return *d;
    if (const auto* d = std::get_if<model_core::ValuesDistribution>(&dist)) return sampleDistribution(*d, sourceRayIndex);
    if (const auto* d = std::get_if<model_core::LinSpaceDistribution>(&dist)) return sampleDistribution(*d, sourceRayIndex);
    RAYX_DETAIL_KERNEL_THROW("invalid distribution type!");
    return 0.0;
}

}  // namespace

ALPAKA_FN_ACC Ray genRay(const int rayPathIndex, const int sourceRayIndex, const int objectId, const model_core::ProductSource& __restrict source,
                         Rng& __restrict rng) {
    const auto pos_x   = sampleDistribution(source.rayOrigin[0], sourceRayIndex);
    const auto pos_y   = sampleDistribution(source.rayOrigin[1], sourceRayIndex);
    const auto pos_z   = sampleDistribution(source.rayOrigin[2], sourceRayIndex);
    const auto dir_phi = sampleDistribution(source.rayAngle[0], sourceRayIndex);
    const auto dir_psi = sampleDistribution(source.rayAngle[1], sourceRayIndex);
    const auto energy  = sampleDistribution(source.rayEnergy, sourceRayIndex);

    const auto frame = frameFromAngles(dir_phi, dir_psi);
    const auto dir   = frame[2];
    const auto pos   = glm::dvec3(pos_x, pos_y, pos_z) + source.originShiftAlongDirection * dir;
    const auto pol   = localToGlobalElectricField(LocalElectricField(source.polarization[0], source.polarization[1]), frame);
    return Ray{pos, dir, energy, 0.0, pol, std::move(rng), rayPathIndex, SOURCE_PATH_EVENT_ID, 0, objectId, objectId, EventType::Emitted};
}

}  // namespace rayx::detail::kernel
