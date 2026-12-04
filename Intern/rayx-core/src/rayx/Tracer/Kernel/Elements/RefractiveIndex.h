#pragma once

#include <alpaka/core/Common.hpp>
#include <complex>

#include "rayx/Tracer/model_core.h"

namespace rayx::detail {

/**
 *  The refractive index of one baked material at one photon energy.
 *
 *  model_core::MaterialTable holds one contiguous energy range per material with n + ik already
 *  baked in, so this is a binary search and a linear interpolation.
 *
 *  `material` is the index used by CoatingLayer::material and the behaviour substrates. A negative
 *  index means vacuum.
 *
 *  TODO: the return type is std::complex because that is what MaterialTable holds. complex
 *  arithmetic is not device callable under cuda, so this has to change together with
 *  ElectricField.h and Rays.h.
 */
ALPAKA_FN_ACC std::complex<double> getRefractiveIndex(double energy, int material, const model_core::MaterialTable& materials);

}  // namespace rayx::detail
