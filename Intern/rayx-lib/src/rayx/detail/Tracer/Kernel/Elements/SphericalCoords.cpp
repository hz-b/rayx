#include "rayx/detail/Tracer/Kernel/Elements/SphericalCoords.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC
void sphericalCoordsToDirection(const double phi, const double psi, glm::dvec3& out_direction) {
    const double cos_psi = glm::cos(psi);
    const double cos_phi = glm::cos(phi);
    const double sin_psi = glm::sin(psi);
    const double sin_phi = glm::sin(phi);

    out_direction = glm::dvec3(cos_psi * sin_phi, cos_psi * cos_phi, -sin_psi);
}

ALPAKA_FN_ACC
void directionToSphericalCoords(const glm::dvec3 direction, double& out_phi, double& out_psi) {
    out_psi = -glm::asin(direction.z);
    out_phi = glm::atan(direction.x, direction.y);
}

}  // namespace rayx::detail::kernel
