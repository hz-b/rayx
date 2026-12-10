/**
 *  @file
 *  @brief Generating rays from a source: sampling the distributions, and the point source.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Tracer/Kernel/Ray.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/// the ray with index `rayPathIndex` of a point source, emitted by the object `objectId`
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::PointSource& __restrict source, Rng& __restrict rng);

}  // namespace rayx::detail::kernel
