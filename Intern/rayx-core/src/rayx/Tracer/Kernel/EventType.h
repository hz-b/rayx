/**
 *  @file
 *  @brief Predicates over EventType for the kernel. Ported from old/Shader/EventType.h.
 *
 *  The enum itself lives in rayx/Rays.h, because the public Rays carries it as a ray attribute. Only
 *  the kernel-side predicates are here.
 *
 *  The old file also defined an `EventTypeMask` with the usual bitwise operators. Nothing ever used
 *  it -- not old/, not the tests -- so it is not ported. (It also had `operator|` computing `&`.)
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

/// a ray is done when its last event is neither an emission nor an element hit
ALPAKA_FN_ACC inline bool isRayTerminated(const EventType eventType) {
    return !(eventType == EventType::Emitted || eventType == EventType::HitElement);
}

ALPAKA_FN_ACC inline void terminateRay(EventType& __restrict dstEventType, const EventType srcEventType) {
    _debug_warn(!isRayTerminated(dstEventType), "ray about to be terminated, but ray is already terminated!");
    _debug_assert(isRayTerminated(srcEventType), "ray about to be terminated, but provided event type (%d) is not a valid termination event type!",
                  static_cast<int>(srcEventType));
    dstEventType = srcEventType;
}

}  // namespace rayx::detail::kernel
