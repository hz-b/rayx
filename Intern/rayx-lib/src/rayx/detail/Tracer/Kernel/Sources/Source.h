/**
 *  @file
 *  @brief Generating a ray from any source: dispatching to the source types.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Tracer/Kernel/Ray.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/**
 *  the ray with index `rayPathIndex` of the whole trace and index `sourceRayIndex` within `source`, emitted by the
 *  object `objectId`.
 *  `sourceRayIndex` only matters to sources that enumerate their rays, the product source.
 */
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int sourceRayIndex, int objectId, const model_core::Source& __restrict source, Rng& __restrict rng);

}  // namespace rayx::detail::kernel
