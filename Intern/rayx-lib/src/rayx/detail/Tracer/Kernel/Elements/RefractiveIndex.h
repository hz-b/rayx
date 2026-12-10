#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Tracer/Kernel/Complex.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

/**
 *  The refractive index of one baked material at one photon energy.
 *
 *  model_core::MaterialTable holds one contiguous energy range per material with n + ik already
 *  baked in, so this is a binary search and a linear interpolation.
 *
 *  `material` is the index used by CoatingLayer::material and the behaviour substrates. A negative
 *  index means vacuum.
 */
ALPAKA_FN_ACC complex::Complex getRefractiveIndex(double energy, int material, const model_core::MaterialTable& materials);

}  // namespace rayx::detail
