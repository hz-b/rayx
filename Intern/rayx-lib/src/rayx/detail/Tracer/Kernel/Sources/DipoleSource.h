/**
 *  @file
 *  @brief Generating rays from a dipole (bending magnet) source: positions on the bending arc, energies after the
 *  Schwinger spectrum, and vertical angles and polarization after the synchrotron radiation's angular distribution.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Tracer/Kernel/Ray.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/// the ray with index `rayPathIndex` of a dipole source, emitted by the object `objectId`
ALPAKA_FN_ACC Ray genRay(int rayPathIndex, int objectId, const model_core::DipoleSource& __restrict source, Rng& __restrict rng);

/// the dipole source as the kernel needs it: its parameters, plus the bounds its rejection sampling needs, derived on the host
model_core::DipoleSource toCoreDipoleSource(const model_ir::DipoleSource& source);

}  // namespace rayx::detail::kernel
