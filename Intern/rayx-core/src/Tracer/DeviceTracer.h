#pragma once

#include <cstring>
#include <vector>

#include "Core.h"
#include "ObjectMask.h"
#include "Rays.h"
#include "Shader/InvocationState.h"
#include "model0.h"

namespace rayx {

/**
 * @brief DeviceTracer is an interface to a tracer implementation
 * we need this interface to remove the actual implementation from the rayx api
 */
class RAYX_API DeviceTracer {
  public:
    virtual ~DeviceTracer() = default;

    virtual model0::Rays trace(
        const std::vector<Object>& beamline,
        const uint64_t seed,
        const bool sequential,
        const int maxEvents,
        const std::vector<bool>& objectRecordMask,
        const RayAttrMask attrRecordMask,
        const int maxBatchSize
    ) = 0;
};

}  // namespace rayx
