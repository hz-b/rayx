/**
 *  @file
 *  @brief Building blocks shared by the sources.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

namespace rayx::detail::kernel {

/// path_event_id of a freshly generated ray: the trace kernel increments it before recording the emitted event, event 0
inline constexpr int SOURCE_PATH_EVENT_ID = -1;

/**
 *  The frame of a ray that leaves at horizontal angle `phi` and vertical angle `psi` away from the main ray (0, 0, 1),
 *  as the columns right, up, forward. Forward is the ray's direction; right is the direction phi grows in, up the one
 *  psi shrinks in, so phi = psi = 0 gives exactly x, y, z. A local electric field is given in this frame: its first
 *  component is horizontal, its second vertical, as seen from the ray.
 *
 *  This is the convention the sources have always used for the direction; SphericalCoords in Kernel/Elements swaps y
 *  and z relative to it, so it must not be used here.
 */
ALPAKA_FN_ACC glm::dmat3 frameFromAngles(double phi, double psi);

}  // namespace rayx::detail::kernel
