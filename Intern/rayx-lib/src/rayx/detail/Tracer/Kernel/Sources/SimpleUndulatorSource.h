/**
 *  @file
 *  @brief Generating rays from a simple undulator source: gaussian position and angles, with the sizes derived from
 *  the electron beam and the undulator's own radiation.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Tracer/Kernel/Ray.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/// the ray with index `rayPathIndex` of an undulator source, emitted by the object `objectId`
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::SimpleUndulatorSource& __restrict source, Rng& __restrict rng);

/// the undulator source as the kernel needs it: the sizes of its position and angle distributions, derived on the host
model_core::SimpleUndulatorSource toCoreSimpleUndulatorSource(const model_ir::SimpleUndulatorSource& source);

}  // namespace rayx::detail::kernel
