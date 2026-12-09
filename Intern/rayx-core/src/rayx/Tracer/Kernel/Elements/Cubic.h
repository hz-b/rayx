/**
 *  @file
 *  @brief Rotation into the frame of a cubic surface.
 *
 *  TODO: document what alpha means and why the x component is dropped. Taken from RAY-UI.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

namespace rayx::detail::kernel {

ALPAKA_FN_ACC glm::dvec3 cubicPosition(const glm::dvec3& __restrict rayPosition, double alpha);

ALPAKA_FN_ACC glm::dvec3 cubicDirection(const glm::dvec3& __restrict rayDirection, double alpha);

}  // namespace rayx::detail::kernel
