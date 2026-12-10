/**
 *  @file
 *  @brief Line density of VLS gratings and reflection zone plates.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/**
 *  variable line spacing for gratings
 *  @param lineDensity general line density
 *  @param normal surface normal at the point of interest
 *  @param z z-coordinate of ray position
 *  @param vls 6 vls parameters given by user
 *  @return line density specifically for this z-coordinate
 */
ALPAKA_FN_ACC double vlsGrating(double lineDensity, glm::dvec3 normal, double z, const double vls[6]);

/**
 *  calculates DX and DZ (line spacing in x and z direction) at a given point for a given direction on the grating
 *  @return (inplace) DX, DZ
 */
ALPAKA_FN_ACC void RZPLineDensity(const glm::dvec3& __restrict position, const glm::dvec3& __restrict normal,
                                  const model_core::RzpBehavior& __restrict b, double& __restrict DX, double& __restrict DZ);

}  // namespace rayx::detail::kernel
