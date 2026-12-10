#include "rayx/detail/Tracer/Kernel/Sources/Source.h"

#include <variant>

#include "rayx/detail/Tracer/Kernel/Sources/DipoleSource.h"
#include "rayx/detail/Tracer/Kernel/Sources/PointSource.h"
#include "rayx/detail/Tracer/Kernel/Sources/ProductSource.h"
#include "rayx/detail/Tracer/Kernel/Sources/SimpleUndulatorSource.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC Ray genRay(const int rayPathIndex, const int sourceRayIndex, const int objectId, const model_core::Source& __restrict source,
                         Rng& __restrict rng) {
    static_assert(std::variant_size_v<model_core::Source> == 4, "genRay handles every Source alternative");

    if (const auto* s = std::get_if<model_core::PointSource>(&source)) return genRay(rayPathIndex, objectId, *s, rng);
    if (const auto* s = std::get_if<model_core::ProductSource>(&source)) return genRay(rayPathIndex, sourceRayIndex, objectId, *s, rng);
    if (const auto* s = std::get_if<model_core::SimpleUndulatorSource>(&source)) return genRay(rayPathIndex, objectId, *s, rng);
    if (const auto* s = std::get_if<model_core::DipoleSource>(&source)) return genRay(rayPathIndex, objectId, *s, rng);
    RAYX_DETAIL_KERNEL_THROW("invalid source type!");
    return Ray{};
}

}  // namespace rayx::detail::kernel
