#include "rayx/Tracer/Kernel/Sources/Bits.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC glm::dvec3 directionFromAngles(const double phi, const double psi) {
    return glm::dvec3(glm::cos(psi) * glm::sin(phi), -glm::sin(psi), glm::cos(psi) * glm::cos(phi));
}

}  // namespace rayx::detail::kernel
