#include "rayx/detail/Tracer/Kernel/Sources/Bits.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC glm::dmat3 frameFromAngles(const double phi, const double psi) {
    const double sinPhi = glm::sin(phi), cosPhi = glm::cos(phi);
    const double sinPsi = glm::sin(psi), cosPsi = glm::cos(psi);

    const auto right   = glm::dvec3(cosPhi, 0.0, -sinPhi);
    const auto up      = glm::dvec3(sinPsi * sinPhi, cosPsi, sinPsi * cosPhi);
    const auto forward = glm::dvec3(cosPsi * sinPhi, -sinPsi, cosPsi * cosPhi);
    return glm::dmat3(right, up, forward);
}

}  // namespace rayx::detail::kernel
