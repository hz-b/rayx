/**
 *  @file
 *  @brief Generating a ray from any source: dispatching to the source types.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Tracer/Kernel/Ray.h"
#include "rayx/Tracer/Kernel/Rng.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail::kernel {

/**
 *  the ray with index `rayPathIndex` of the whole trace and index `sourceRayIndex` within `source`, emitted by the
 *  object `objectId`.
 *
 *  Only PointSource and ProductSource are supported yet; model lowering (collect in Tracer/model_ir_to_core.h)
 *  refuses the others, so no other alternative reaches the kernel.
 */
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int sourceRayIndex, int objectId, const model_core::Source& __restrict source, Rng& __restrict rng);

}  // namespace rayx::detail::kernel
