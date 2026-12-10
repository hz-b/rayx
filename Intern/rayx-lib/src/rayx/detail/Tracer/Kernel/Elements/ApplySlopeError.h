/**
 *  @file
 *  @brief Perturbing a surface normal by its slope error.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/**
 *  Turns the normal vector through x_rad and z_rad.
 *  @param normal the normal vector
 *  @param x_rad angle in rad for the x axis
 *  @param z_rad angle in rad for the z axis
 *  @return the modified normal vector
 */
ALPAKA_FN_ACC glm::dvec3 normalCartesian(glm::dvec3 normal, double x_rad, double z_rad);

/**
 *  Turns the normal vector through x_rad and z_rad, in cylindrical coordinates.
 *  @param normal the normal vector
 *  @param x_rad angle in rad for the x axis
 *  @param z_rad angle in rad for the z axis
 *  @return the modified normal vector
 */
ALPAKA_FN_ACC glm::dvec3 normalCylindrical(glm::dvec3 normal, double x_rad, double z_rad);

/// how the slope error perturbs the normal. Cylindrical is only relevant for an ellipsoid.
enum class SlopeErrorOrientation {
    Cartesian   = 0,
    Cylindrical = 1,
};

/**
 *  Adds slope error to the normal.
 *
 *  @return a new normal if there is a slope error in either direction, the unmodified normal
 *          otherwise.
 */
ALPAKA_FN_ACC glm::dvec3 applySlopeError(glm::dvec3 normal, const model_core::SlopeError& __restrict error, SlopeErrorOrientation orientation,
                                         Rng& __restrict rng);

}  // namespace rayx::detail::kernel
