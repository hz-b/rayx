/**
 *  @file
 *  @brief What happens to a ray at the element it hit, one function per behavior.
 *
 *  Each `behave*` function gets a `Ray ray` (in element-coords), the element's behavior and the `CollisionPoint col`.
 *  `col.hitpoint` expresses where the given ray will hit the element (in element-coords).
 *  `col.normal` expresses the normal of the surface, at `col.hitpoint` (in element-coords).
 *  The ray has already been moved to the hitpoint, and its object_id has been set accordingly.
 *
 *  The `behave*` functions will
 *  - change the rays direction, typically by reflecting using the normal
 *  - change the rays electric field
 *  - potentially absorb the ray (by calling `terminateRay(_, EventType::Absorbed)`)
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Tracer/Kernel/Elements/Collision.h"
#include "rayx/Tracer/Kernel/Ray.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC void behaveCrystal(Ray& __restrict ray, const model_core::CrystalBehavior& __restrict crystal, const CollisionPoint& __restrict col);
ALPAKA_FN_ACC void behaveSlit(Ray& __restrict ray, const model_core::SlitBehavior& __restrict slit);
ALPAKA_FN_ACC void behaveRZP(Ray& __restrict ray, const model_core::RzpBehavior& __restrict rzp, const CollisionPoint& __restrict col);
ALPAKA_FN_ACC void behaveGrating(Ray& __restrict ray, const model_core::GratingBehavior& __restrict grating, const CollisionPoint& __restrict col);
ALPAKA_FN_ACC void behaveMirror(Ray& __restrict ray, const model_core::MirrorBehavior& __restrict mirror, const CollisionPoint& __restrict col,
                                const model_core::MaterialTable& __restrict materials);
ALPAKA_FN_ACC void behaveFoil(Ray& __restrict ray, const model_core::FoilBehavior& __restrict foil, const CollisionPoint& __restrict col,
                              const model_core::MaterialTable& __restrict materials);
ALPAKA_FN_ACC void behaveAperture(Ray& __restrict ray, const model_core::ApertureBehavior& __restrict aperture);
ALPAKA_FN_ACC void behaveDetector(Ray& __restrict ray);
ALPAKA_FN_ACC void behave(Ray& __restrict ray, const CollisionPoint& __restrict col, const model_core::Behavior& __restrict behavior,
                          const model_core::MaterialTable& __restrict materials);

}  // namespace rayx::detail::kernel
