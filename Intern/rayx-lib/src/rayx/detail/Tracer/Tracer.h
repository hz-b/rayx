#pragma once

#include <memory>

#include "rayx/detail/Model/model_api.h"
#include "rayx/detail/Rays.h"
#include "rayx/detail/Tracer/DeviceConfig.h"

namespace rayx::detail {
// the backend behind a Tracer. declared only, so that this header does not pull in rayx's internal model
class ITracerImpl;
}  // namespace rayx::detail

namespace rayx {

//////////////////////////////////////////////////////////////
// tracing
//////////////////////////////////////////////////////////////

/**
 *  Requires one source, at index 0 of the beamline's objects, and no other sources. Each ray visits the elements in
 *  the order they are listed, each at most once, and ends at the first one it misses.
 */
struct TraceModeSequential {};

/**
 *  Each ray goes on to the nearest element ahead of it, whichever that is, until it hits none, is absorbed or reaches
 *  maxEvents: elements in any order, any of them any number of times, from either face. The order of the objects does
 *  not matter, and there may be any number of sources, anywhere among them.
 */
struct TraceModeNonSequential {
    /// the most events a path records, its emission included; >= 1. A ray that reaches it with a hit and would still hit
    /// an element ends there, that hit's event TooManyEvents. The emission stays Emitted: with 1, a path records only its
    /// emission. nullopt: 8 + 2 * the number of objects
    std::optional<int> maxEvents;
};
using TraceMode = std::variant<TraceModeSequential, TraceModeNonSequential>;

struct TraceParams {
    uint64_t seed;  ///< feeds every random draw: the same seed gives bit identical events
    TraceMode traceMode;
    /// whether each object's events are recorded; the others are traced as usual. Empty: every object's events are
    /// recorded. Otherwise it must have exactly one entry per object: the same size as `beamline.objects`
    std::vector<bool> objectRecordMask;
    RayAttrMask attrRecordMask;  ///< the attributes to record; exactly these columns of the result are filled
    /// rays per batch, a memory knob only: the result is bit identical for any batch size. >= 1; nullopt chooses one
    std::optional<int> maxBatchSize;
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
