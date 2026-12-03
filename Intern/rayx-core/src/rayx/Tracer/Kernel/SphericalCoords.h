/**
 *  @file
 *  @brief Direction to spherical angles and back. Ported from old/Shader/SphericalCoords.h.
 *
 *  Consider https://en.wikipedia.org/wiki/Spherical_coordinate_system, but with the radius fixed at
 *  r = 1, since we only care to express direction and not distance.
 *
 *  The definitions of phi and psi might differ from their definitions elsewhere, because we
 *  exchanged y with z while fixing XZ as the primary plane in the kernel.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

namespace rayx::detail::kernel {

ALPAKA_FN_ACC void sphericalCoordsToDirection(double phi, double psi, glm::dvec3& out_direction);
ALPAKA_FN_ACC void directionToSphericalCoords(glm::dvec3 direction, double& out_phi, double& out_psi);

}  // namespace rayx::detail::kernel
