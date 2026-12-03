/**
 *  @file
 *  @brief Rotation into the frame of a cubic surface. Ported from old/Shader/Cubic.h.
 *
 *  TODO: the old file said "TODO: doku" and it still applies -- what alpha means and why the x
 *  component is dropped is not written down anywhere. Taken from RAY-UI.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

namespace rayx::detail::kernel {

ALPAKA_FN_ACC glm::dvec3 cubicPosition(const glm::dvec3& __restrict rayPosition, double alpha);

ALPAKA_FN_ACC glm::dvec3 cubicDirection(const glm::dvec3& __restrict rayDirection, double alpha);

}  // namespace rayx::detail::kernel
