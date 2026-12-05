/**
 *  @file
 *  @brief Building blocks shared by the sources.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

namespace rayx::detail::kernel {

/// path_event_id of a freshly generated ray: the trace kernel increments it before recording the emitted event, event 0
inline constexpr int SOURCE_PATH_EVENT_ID = -1;

/**
 *  The direction a ray leaves at, given its horizontal angle `phi` and vertical angle `psi` away from the main ray
 *  (0, 0, 1). This is the convention the sources have always used; SphericalCoords in Kernel/Elements swaps y and z
 *  relative to it, so it must not be used here.
 */
ALPAKA_FN_ACC glm::dvec3 directionFromAngles(double phi, double psi);

}  // namespace rayx::detail::kernel
