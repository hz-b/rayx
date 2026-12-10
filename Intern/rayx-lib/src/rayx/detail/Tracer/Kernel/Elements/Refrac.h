/**
 *  @file
 *  @brief Refraction of a ray at a grating and at a plain interface.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

#include "rayx/detail/Tracer/Kernel/Ray.h"

namespace rayx::detail::kernel {

/**
 *  calculates refracted ray
 *  @param ray Ray
 *  @param normal normal at intersection point of ray and element -> for planes normal is always the same (0,1,0) -> no need to rotate
 *  but we do anyways.
 *  @param az linedensity in z direction
 *  @param ax linedensity in x direction
 *  @return refracted ray (position unchanged, direction changed), weight = EventType::BeyondHorizon if "ray beyond horizon"
 */
ALPAKA_FN_ACC void refrac2D(Ray& __restrict ray, glm::dvec3 normal, double az, double ax);

/**
 *  Simple refraction for double precision vectors
 *  @param I incident vector
 *  @param N normal vector at the point of intersection
 *  @param eta ratio of refractive indices (n1/n2)
 *  @return refracted vector, or zero vector if total internal reflection occurs
 */
ALPAKA_FN_ACC glm::dvec3 refract_dvec3(glm::dvec3 I, glm::dvec3 N, double eta);

}  // namespace rayx::detail::kernel
