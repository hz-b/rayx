/**
 *  @file
 *  @brief Generating rays from a source: sampling the distributions, and the point source.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Tracer/Kernel/Rng.h"
#include "rayx/Tracer/Kernel/Ray.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail::kernel {

/// one sample of `dist`; a plain double is a fixed value and draws no random number
ALPAKA_FN_ACC double genDistribution(const model_core::Distribution& __restrict dist, Rng& __restrict rng);

/// the ray with index `rayPathIndex` of a point source, emitted by the object `objectId`
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::PointSource& __restrict source, Rng& __restrict rng);

/**
 *  the ray with index `rayPathIndex` of `source`.
 *
 *  Only PointSource is supported yet; model lowering (collect in Tracer/model_ir_to_core.h) refuses the others, so
 *  no other alternative reaches the kernel.
 */
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::Source& __restrict source, Rng& __restrict rng);

}  // namespace rayx::detail::kernel
