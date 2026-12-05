#include "rayx/Tracer/Kernel/Sources/ProductSource.h"

#include <array>
#include <glm.hpp>
#include <utility>
#include <variant>

#include "rayx/Tracer/Kernel/ElectricField.h"
#include "rayx/Tracer/Kernel/EventType.h"
#include "rayx/Tracer/Kernel/Sources/Bits.h"
#include "rayx/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

namespace {

/// the value with index `idx` of `dist`; a plain double is a fixed value and has only index 0
ALPAKA_FN_ACC double sampleDistribution(const model_core::ProductDistribution& __restrict dist, const int idx) {
    static_assert(std::variant_size_v<model_core::ProductDistribution> == 2, "sampleDistribution handles every ProductDistribution alternative");

    if (const auto* d = std::get_if<double>(&dist)) return *d;
    if (const auto* d = std::get_if<model_core::ValuesDistribution>(&dist)) return d->values[idx];
    RAYX_DETAIL_KERNEL_THROW("invalid distribution type!");
    return 0.0;
}

/**
 *  splits `sourceRayIndex` into one value index per distribution, as the digits of a number whose digit i counts up
 *  to dims[i]: the first distribution varies fastest. What remains after the last digit is the repetition of the
 *  combination, which needs no index. Done in one place, so that the order of the rays does not depend on the order
 *  the distributions are sampled in.
 */
ALPAKA_FN_ACC std::array<int, 6> valueIndices(int sourceRayIndex, const std::array<int, 6>& __restrict dims) {
    std::array<int, 6> indices;
    for (int i = 0; i < 6; ++i) {
        indices[i] = sourceRayIndex % dims[i];
        sourceRayIndex /= dims[i];
    }
    return indices;
}

}  // namespace

ALPAKA_FN_ACC Ray genRay(const int rayPathIndex, const int sourceRayIndex, const int objectId, const model_core::ProductSource& __restrict source,
                         Rng& __restrict rng) {
    const auto idx = valueIndices(sourceRayIndex, source.dims);

    // NOTE: changing idx order breaks determinism of ray order
    const auto pos_x   = sampleDistribution(source.rayOrigin[0], idx[0]);
    const auto pos_y   = sampleDistribution(source.rayOrigin[1], idx[1]);
    const auto pos_z   = sampleDistribution(source.rayOrigin[2], idx[2]);
    const auto dir_phi = sampleDistribution(source.rayAngle[0], idx[3]);
    const auto dir_psi = sampleDistribution(source.rayAngle[1], idx[4]);
    const auto energy  = sampleDistribution(source.photonEnergy, idx[5]);

    const auto frame = frameFromAngles(dir_phi, dir_psi);
    const auto dir   = frame[2];
    const auto pos   = glm::dvec3(pos_x, pos_y, pos_z) + source.originShiftAlongDirection * dir;
    const auto pol   = localToGlobalElectricField(LocalElectricField(source.polarization[0], source.polarization[1]), frame);
    return Ray{pos, dir, energy, 0.0, pol, std::move(rng), rayPathIndex, SOURCE_PATH_EVENT_ID, 0, objectId, objectId, EventType::Emitted};
}

}  // namespace rayx::detail::kernel
