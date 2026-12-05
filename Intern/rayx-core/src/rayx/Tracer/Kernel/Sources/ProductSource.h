/**
 *  @file
 *  @brief Generating rays from a product source: one ray per combination of the distributions' values.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Tracer/Kernel/Ray.h"
#include "rayx/Tracer/Kernel/Rng.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail::kernel {

/**
 *  the ray with index `rayPathIndex` of the whole trace and index `sourceRayIndex` within the product source `source`,
 *  emitted by the object `objectId`. `sourceRayIndex` picks the combination of values, see
 *  model_core::ProductSource::dims; the rays of a combination repeat it numRaysPerCombination times.
 */
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int sourceRayIndex, int objectId, const model_core::ProductSource& __restrict source,
                         Rng& __restrict rng);

}  // namespace rayx::detail::kernel
