#pragma once

#include <memory>

#include "rayx/Tracer/DeviceConfig.h"
#include "rayx/Tracer/ITracerImpl.h"
#include "rayx/Model/model_api.h"

namespace rayx {

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

struct TraceModeSequential {};  // requires one source at `beamline objects index = 0` and no other sources
struct TraceModeNonSequential {
    std::optional<int> maxEvents;
};
using TraceMode = std::variant<TraceModeSequential, TraceModeNonSequential>;

struct TraceParams {
    uint64_t seed;
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;
    RayAttrMask attrRecordMask;
    std::optional<int> maxBatchSize;
};

class RAYX_API Tracer {
  public:
    /// traces on the device that `deviceConfig` selected; by default on the best available one
    explicit Tracer(const DeviceConfig& deviceConfig = DeviceConfig());

    /// not thread save. create multiple Tracer instances for multi-threading.
    Rays trace(const model_api::Beamline& beamline, const TraceParams& traceParams);

  private:
    // use pimpl to hide the implementation from the rayx api.
    // requires an interface, because impl is a template class.
    std::shared_ptr<detail::ITracerImpl> m_impl;
};

}  // namespace rayx
