#pragma once

#include <memory>

#include "DeviceConfig.h"
#include "ITracerImpl.h"
#include "model_api.h"

namespace rayx {

class Tracer {
  public:
    /// traces on the device that `deviceConfig` selected; by default on the best available one
    explicit Tracer(const common::DeviceConfig& deviceConfig = common::DeviceConfig());

    /// not thread save. create multiple Tracer instances for multi-threading.
    common::Rays trace(const model_api::Beamline& beamline, const model_api::TraceParams& traceParams);

  private:
    // use pimpl to hide the implementation from the rayx api.
    // requires an interface, because impl is a template class.
    std::shared_ptr<detail::ITracerImpl> m_impl;
};

}  // namespace rayx
