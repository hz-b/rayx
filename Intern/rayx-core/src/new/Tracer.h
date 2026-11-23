#pragma once

#include <memory>

#include "DeviceConfig.h"
#include "ITracerImpl.h"

namespace rayx {

class Tracer {
  public:
    Tracer(const DeviceConfig& deviceConfig = DeviceConfig().enableBestDevice());

    /// not thread save
    rayx::common::Rays trace(const Beamline& beamline, const TraceParams& traceParams);

  private:
    // we use pimpl to hide the actual implementation of the tracer from the rayx api
    std::shared_ptr<detail::ITracerImpl> m_impl;
};

}  // namespace rayx
