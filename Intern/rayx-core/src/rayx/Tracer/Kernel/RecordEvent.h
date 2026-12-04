/**
 *  @file
 *  @brief Loading a ray from the attribute arrays and writing events back.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/Rand.h"
#include "rayx/Tracer/Kernel/RaysView.h"
#include "rayx/Tracer/Kernel/Ray.h"

namespace rayx::detail::kernel {

/**
 *  Slot of the `numRecorded`-th event of ray `gid`.
 *
 *  Strided rather than blocked, so that the same event index of consecutive rays lands in
 *  consecutive slots and the stores coalesce. `gridStride` is the batch's ray count; see
 *  TraceKernelConstState::outputEventsGridStride.
 */
ALPAKA_FN_ACC inline int getRecordIndex(const int gid, const int numRecorded, const int gridStride) { return gid + numRecorded * gridStride; }

template <RayAttr>
inline constexpr bool unmappedRayAttr = false;

/**
 *  The member of `ray` that holds attribute `A`, as a reference; const if `ray` is.
 *
 *  This is the one place that maps the ray attributes of rayx/Rays.h onto the members of Ray.
 *  loadRay and storeRay iterate RAYX_RAY_ATTRS through it, so an attribute added there without a
 *  mapping here is a compile error rather than a silently dropped column.
 */
template <RayAttr A, typename R>
ALPAKA_FN_ACC inline auto& rayAttr(R& __restrict ray) {
    if constexpr (A == RayAttr::PathId) return ray.path_id;
    else if constexpr (A == RayAttr::PathEventId) return ray.path_event_id;
    else if constexpr (A == RayAttr::PositionX) return ray.position.x;
    else if constexpr (A == RayAttr::PositionY) return ray.position.y;
    else if constexpr (A == RayAttr::PositionZ) return ray.position.z;
    else if constexpr (A == RayAttr::DirectionX) return ray.direction.x;
    else if constexpr (A == RayAttr::DirectionY) return ray.direction.y;
    else if constexpr (A == RayAttr::DirectionZ) return ray.direction.z;
    else if constexpr (A == RayAttr::ElectricFieldX) return ray.electric_field.x;
    else if constexpr (A == RayAttr::ElectricFieldY) return ray.electric_field.y;
    else if constexpr (A == RayAttr::ElectricFieldZ) return ray.electric_field.z;
    else if constexpr (A == RayAttr::OpticalPathLength) return ray.optical_path_length;
    else if constexpr (A == RayAttr::Energy) return ray.energy;
    else if constexpr (A == RayAttr::Order) return ray.order;
    else if constexpr (A == RayAttr::ObjectId) return ray.object_id;
    else if constexpr (A == RayAttr::SourceId) return ray.source_id;
    else if constexpr (A == RayAttr::EventType) return ray.event_type;
    else if constexpr (A == RayAttr::RandCounter) return ray.rand.counter;
    else static_assert(unmappedRayAttr<A>, "this ray attribute has no member in Ray");
}

ALPAKA_FN_ACC inline Ray loadRay(const int i, const RaysView& __restrict rays) {
    Ray ray;
#define X(snake, upper_snake, camel, pascal, type) rayAttr<RayAttr::pascal>(ray) = rays.camel[i];
    RAYX_RAY_ATTRS(X)
#undef X
    return ray;
}

ALPAKA_FN_ACC inline void storeRay(const int i, RaysView& __restrict rays, const Ray& __restrict ray) {
#define X(snake, upper_snake, camel, pascal, type) rays.camel[i] = rayAttr<RayAttr::pascal>(ray);
    RAYX_RAY_ATTRS(X)
#undef X
}

/**
 *  Writes `ray` into event slot `i`, honouring both record masks.
 *
 *  @return whether the event was written. False means the object is not being recorded, and the
 *          slot stays untouched -- the caller must not count it.
 */
ALPAKA_FN_ACC inline bool storeRay(const int i, bool* __restrict eventStoreFlags, RaysView& __restrict rays, const Ray& __restrict ray,
                                   const bool* __restrict objectRecordMask, const int objectIndex, const RayAttrMask attrRecordMask) {
    // TODO: should we do a syncwarp here, to make the whole warp access gmem?

    // object record mask
    if (!objectRecordMask[objectIndex]) return false;

    // attribute record mask
#define X(snake, upper_snake, camel, pascal, type) \
    if (!!(attrRecordMask & RayAttrMask::pascal)) rays.camel[i] = rayAttr<RayAttr::pascal>(ray);
    RAYX_RAY_ATTRS(X)
#undef X

    // mark as stored
    eventStoreFlags[i] = true;
    return true;
}

}  // namespace rayx::detail::kernel
