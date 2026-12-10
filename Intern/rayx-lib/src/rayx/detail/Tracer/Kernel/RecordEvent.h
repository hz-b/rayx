/**
 *  @file
 *  @brief Loading a ray from the attribute arrays and writing events back.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Rays.h"
#include "rayx/detail/Tracer/Kernel/Ray.h"
#include "rayx/detail/Tracer/Kernel/RaysView.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"

namespace rayx::detail::kernel {

/**
 *  Slot of the `numRecorded`-th event of ray `gid`.
 *
 *  Strided rather than blocked, so that the same event index of consecutive rays lands in
 *  consecutive slots and the stores coalesce. `gridStride` is the batch's ray count rounded up for
 *  alignment; see TraceKernelConstState::outputEventsGridStride.
 */
ALPAKA_FN_ACC inline int getRecordIndex(const int gid, const int numRecorded, const int gridStride) { return gid + numRecorded * gridStride; }

ALPAKA_FN_ACC inline Ray loadRay(const int i, const RaysView& __restrict rays) {
    Ray ray;
#define X(snake, upper_snake, camel, pascal, type) mapRayAttr<RayAttr::pascal>(ray) = rays.camel[i];
    RAYX_RAY_ATTRS(X)
#undef X
    return ray;
}

ALPAKA_FN_ACC inline void storeRay(const int i, RaysView& __restrict rays, const Ray& __restrict ray){
#define X(snake, upper_snake, camel, pascal, type) rays.camel[i] = mapRayAttr<RayAttr::pascal>(ray);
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
    if (containsAnyOf(attrRecordMask, RayAttrMask::pascal)) rays.camel[i] = mapRayAttr<RayAttr::pascal>(ray);
    RAYX_RAY_ATTRS(X)
#undef X

    // mark as stored
    eventStoreFlags[i] = true;
    return true;
}

}  // namespace rayx::detail::kernel
