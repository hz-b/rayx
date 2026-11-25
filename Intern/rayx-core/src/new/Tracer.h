#pragma once

#include <memory>

#include "DeviceConfig.h"
#include "ITracerImpl.h"

namespace rayx {

class Tracer {
  public:
    Tracer(const DeviceConfig& deviceConfig = DeviceConfig().enableBestDevice());

    /// not thread save. create multiple Tracer instances for multi-threading.
    rayx::common::Rays trace(const Beamline& beamline, const TraceParams& traceParams);

  private:
    // use pimpl to hide the implementation from the rayx api.
    // requires an interface, because impl is a template class.
    std::shared_ptr<detail::ITracerImpl> m_impl;
};

}  // namespace rayx
