#include "rayx/Tracer/Kernel/RefractiveIndex.h"

namespace rayx::detail {

ALPAKA_FN_ACC
std::complex<double> getRefractiveIndex(const double energy, const int material, const model_core::MaterialTable& materials) {
    if (material < 0) return std::complex<double>(1.0, 0.0);  // vacuum

    // TODO: the old code threw here when the material index was out of range. restore a diagnostic
    // once we decide how a kernel reports a broken beamline.
    if (material >= materials.numMaterials) return std::complex<double>(1.0, 0.0);

    const auto first = materials.offsets[material];
    const auto last  = materials.offsets[material + 1];  // exclusive
    // TODO: an empty range means the material was never baked. same question as above.
    if (first >= last) return std::complex<double>(1.0, 0.0);

    auto low  = static_cast<int>(first);
    auto high = static_cast<int>(last) - 1;

    // TODO: outside the tabulated range the value is clamped to the nearest end rather than
    // extrapolated or refused. confirm that this is what we want -- the old code let the
    // interpolation run past the edge instead.
    if (energy <= materials.energies[low]) return materials.refractiveIndices[low];
    if (energy >= materials.energies[high]) return materials.refractiveIndices[high];

    // invariant: energies[low] <= energy < energies[high], and the energies increase strictly
    while (high - low > 1) {
        const auto center = (low + high) / 2;
        if (energy < materials.energies[center])
            high = center;
        else
            low = center;
    }

    const auto t = (energy - materials.energies[low]) / (materials.energies[high] - materials.energies[low]);
    return materials.refractiveIndices[low] + t * (materials.refractiveIndices[high] - materials.refractiveIndices[low]);
}

}  // namespace rayx::detail
