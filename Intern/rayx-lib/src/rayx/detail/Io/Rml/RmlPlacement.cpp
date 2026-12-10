#include <algorithm>
#include <cmath>

#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Io/Rml/RmlTranslate.h"

namespace rayx::detail::rml {

namespace {

/**
 *  the rotation closest to `a`: the orthogonal factor of its polar decomposition, a (a^T a)^(-1/2). By Newton's
 *  iteration r <- (r + r^-T) / 2, which converges quadratically from a nearly orthonormal start; a few steps reach
 *  machine precision for the frames accepted here.
 */
glm::dmat3 closestRotation(const glm::dmat3& a) {
    glm::dmat3 r = a;
    for (int i = 0; i < 10; ++i) r = 0.5 * (r + glm::transpose(glm::inverse(r)));
    return r;
}

}  // namespace

glm::dmat4 readPlacement(ObjectReader& reader) {
    const glm::dvec3 position = reader.vec3("worldPosition");
    const glm::dvec3 x        = reader.vec3("worldXdirection");
    const glm::dvec3 y        = reader.vec3("worldYdirection");
    const glm::dvec3 z        = reader.vec3("worldZdirection");

    // Ray-UI writes up to 16 digits, scripts and hand-written files sometimes 3 to 6: such a frame is replaced by the
    // rotation closest to it, since rayx places objects with rigid transforms
    constexpr double tolerance = 1e-2;
    constexpr double precision = 1e-5;
    double deviation           = 0;
    for (const auto& v : {x, y, z}) deviation = std::max(deviation, std::abs(glm::length(v) - 1.0));
    for (const double d : {glm::dot(x, y), glm::dot(y, z), glm::dot(z, x)}) deviation = std::max(deviation, std::abs(d));
    if (deviation > tolerance) reader.fail("worldXdirection", "and the other world directions are not an orthonormal frame");
    if (deviation > precision)
        RAYX_VERB << "RAY-UI import: " << reader.describe() << ": the world directions deviate from an orthonormal frame by " << deviation
                  << ", using the closest rotation";
    if (glm::dot(glm::cross(x, y), z) < 0) reader.fail("worldZdirection", "makes the world directions a left-handed frame");

    const auto rotation = closestRotation(glm::dmat3(x, y, z));
    glm::dmat4 m(rotation);
    m[3] = glm::dvec4(position, 1);
    return m;
}

}  // namespace rayx::detail::rml
