#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Core.h"
#include "DeviceConfig.h"
#include "DeviceTracer.h"

// Abstract Tracer base class.
namespace rayx {

// this value is picked in a 'good' way if it can divide number of rays without rest. for a number of rays picked by humans, this
// value is probably good. though, if it could be power of two, the shader would benefit
constexpr int DEFAULT_BATCH_SIZE = 100000;

class RAYX_API Tracer {
  public:
    /**
     * @brief Construct a new Tracer object
     * @param deviceConfig Configuration for the device to be used for tracing
     */
    Tracer(const DeviceConfig& deviceConfig = DeviceConfig().enableBestDevice());

    // TODO: doc
    model0::Rays trace(model0::Beamline beamline, model0::TraceParams traceParams);

  private:
    std::shared_ptr<DeviceTracer> m_deviceTracer;
};

}  // namespace rayx
