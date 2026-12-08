#pragma once

#include <memory>

#include "rayx/Model/model_api.h"
#include "rayx/Tracer/DeviceConfig.h"
#include "rayx/Tracer/ITracerImpl.h"

namespace rayx {

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

/**
 *  Requires one source, at index 0 of the beamline's objects, and no other sources. Each ray visits the elements in
 *  the order they are listed, each at most once, and ends at the first one it misses.
 */
struct TraceModeSequential {};

/// not implemented yet: tracing with it throws UnimplementedError
struct TraceModeNonSequential {
    std::optional<int> maxEvents;
};
using TraceMode = std::variant<TraceModeSequential, TraceModeNonSequential>;

struct TraceParams {
    uint64_t seed;  ///< feeds every random draw: the same seed gives bit identical events
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;  ///< one entry per object: whether its events are recorded. the others are traced as usual
    RayAttrMask attrRecordMask;          ///< the attributes to record; exactly these columns of the result are filled
    std::optional<int> maxBatchSize;     ///< rays per batch, a memory knob only: the result is bit identical for any batch size
};

class RAYX_API Tracer {
  public:
    /// traces on the device that `deviceConfig` selected; by default on the best available one
    explicit Tracer(const DeviceConfig& deviceConfig = DeviceConfig());

    /**
     *  traces `beamline` and returns the recorded events (see Rays). A Tracer keeps no state between traces that
     *  affects the result. The cpu backends agree to round-off.
     *
     *  not thread safe. create multiple Tracer instances for multi-threading.
     */
    Rays trace(const model_api::Beamline& beamline, const TraceParams& traceParams);

  private:
    // use pimpl to hide the implementation from the rayx api.
    // requires an interface, because impl is a template class.
    std::shared_ptr<detail::ITracerImpl> m_impl;
};

}  // namespace rayx
