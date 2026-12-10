/**
 *  @file
 *  @brief Finding where a ray meets an element's surface.
 *
 *  An element's SurfaceElementGeometry carries its area, curvature and slope error; its transform is
 *  looked up by object id through surfaceElementObjectIds.
 *
 *  The numerical bodies keep the `pow(float(x), 2.0)` casts in the
 *  cubic solver. Those truncate to single precision inside double arithmetic, which is faithful to
 *  RAY-UI and to what the reference data was produced with -- do not "fix" them.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>
#include <optional>

#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail::kernel {

struct CollisionPoint {
    glm::dvec3 hitpoint;
    glm::dvec3 normal;
};
static_assert(std::is_trivially_copyable_v<CollisionPoint>);

/**
 *  NOTE: reading these on the device needs --expt-relaxed-constexpr, and only through
 *  `operator bool`/`has_value`/`operator*`. `value()` pulls in a throw helper that is not constexpr.
 *  See other/complex-and-variant.md.
 */
using OptCollisionPoint = std::optional<CollisionPoint>;

struct CollisionWithElement {
    CollisionPoint point;
    int elementIndex;
};
static_assert(std::is_trivially_copyable_v<CollisionWithElement>);
using OptCollisionWithElement = std::optional<CollisionWithElement>;

ALPAKA_FN_ACC OptCollisionPoint getQuadricCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                                    const model_core::QuadricCurvature& __restrict q);

ALPAKA_FN_ACC OptCollisionPoint getCubicCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                                  const model_core::CubicCurvature& __restrict cu);

ALPAKA_FN_ACC OptCollisionPoint getToroidCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                                   const model_core::ToroidCurvature& __restrict toroid, bool isTriangul);

ALPAKA_FN_ACC OptCollisionPoint getPlaneCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection);

ALPAKA_FN_ACC OptCollisionPoint findCollisionInElementCoordsWithoutSlopeError(const glm::dvec3& __restrict rayPosition,
                                                                              const glm::dvec3& __restrict rayDirection,
                                                                              const model_core::Curvature& __restrict curvature,
                                                                              const model_core::Area& __restrict area, bool isTriangul);

ALPAKA_FN_ACC OptCollisionPoint findCollisionInElementCoords(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                                             const model_core::SurfaceElementGeometry& __restrict geometry, Rng& __restrict rng);

/**
 *  The nearest element the ray collides with, searching all of them.
 *
 *  @param objectTransforms indexed by object id, so element `i` uses `objectTransforms[objectIds[i]]`
 *  @param objectIds        maps an element index to its object id
 */
ALPAKA_FN_ACC OptCollisionWithElement findCollisionWithElements(glm::dvec3 rayPosition, glm::dvec3 rayDirection,
                                                                const model_core::SurfaceElementGeometry* __restrict geometries,
                                                                const model_core::Transform* __restrict objectTransforms,
                                                                const int* __restrict objectIds, int numSurfaceElements, Rng& __restrict rng);

/// whether a ray at `rayPosition` along `rayDirection`, both global, would hit any element ahead of it. Draws no random
/// number
ALPAKA_FN_ACC bool hitsAnyElement(glm::dvec3 rayPosition, glm::dvec3 rayDirection, const model_core::SurfaceElementGeometry* __restrict geometries,
                                  const model_core::Transform* __restrict objectTransforms, const int* __restrict objectIds, int numSurfaceElements);

}  // namespace rayx::detail::kernel
