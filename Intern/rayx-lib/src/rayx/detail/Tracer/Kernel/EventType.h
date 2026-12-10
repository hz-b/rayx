/**
 *  @file
 *  @brief Predicates over EventType for the kernel.
 *
 *  The enum itself lives in rayx/detail/Rays.h, because the public Rays carries it as a ray attribute. Only
 *  the kernel-side predicates are here.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/detail/Rays.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

/// a ray is done when its last event is neither an emission nor an element hit
ALPAKA_FN_ACC inline bool isRayTerminated(const EventType eventType) {
    return !(eventType == EventType::Emitted || eventType == EventType::HitElement);
}

ALPAKA_FN_ACC inline void terminateRay(EventType& __restrict dstEventType, const EventType srcEventType) {
    RAYX_DETAIL_KERNEL_DEBUG_WARN(!isRayTerminated(dstEventType), "ray about to be terminated, but ray is already terminated!");
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(isRayTerminated(srcEventType),
                                    "ray about to be terminated, but provided event type (%d) is not a valid termination event type!",
                                    static_cast<int>(srcEventType));
    dstEventType = srcEventType;
}

}  // namespace rayx::detail::kernel
