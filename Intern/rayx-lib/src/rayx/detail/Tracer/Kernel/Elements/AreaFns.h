/**
 *  @file
 *  @brief Predicates and key points of an element's area.
 *
 *  An area lives in the element's (x, z) plane, so
 *  "height" is the extent along z.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>

#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

/// whether the point (x, z) lies within the area
ALPAKA_FN_ACC bool inArea(const model_core::Area& __restrict area, double x, double z);

/**
 *  A matrix M where (M[i].x, M[i].z) are the key points of the area, typically points on its
 *  boundary. Column order is top-right, bottom-left, top-left, bottom-right -- except for an
 *  ellipse, where it is right, top, left, bottom.
 */
ALPAKA_FN_ACC glm::dmat4 keyAreaPoints(const model_core::Area& __restrict area);

/// width and height of the area's bounding box
ALPAKA_FN_ACC glm::dvec2 areaBoundingBox(const model_core::Area& __restrict area);

/**
 *  Checks that a1 is a subset of a2 and reports otherwise.
 *
 *  Might not find every violation -- it only tests a1's key points -- but should find most.
 *  Ellipse versus trapezoid is the weak case.
 */
ALPAKA_FN_ACC void assertAreaSubset(const model_core::Area& __restrict a1, const model_core::Area& __restrict a2);

}  // namespace rayx::detail::kernel
