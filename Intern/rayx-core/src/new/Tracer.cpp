#include "Tracer.h"

#include <memory>

#include "Backends.h"
#include "Debug/Debug.h"
#include "TracerImpl.h"
#include "model_api_to_ir.h"

namespace {

using rayx::detail::Device;
using rayx::detail::ITracerImpl;

/// opens `device` on its own backend. a DeviceConfig only ever lists devices of backends that this
/// build has, so every type that arrives here is covered by the backend table.
std::shared_ptr<ITracerImpl> createTracerImpl(const Device& device) {
    switch (device.type) {
#define X(TYPE, TAG) \
    case TYPE: return std::make_shared<rayx::detail::TracerImpl<TAG>>(device.platformIndex);
        RAYX_FOR_EACH_COMPILED_BACKEND(X)
#undef X
        default:
            RAYX_EXIT << "this build cannot trace on a " << rayx::api::toString(device.type) << " device";
            return nullptr;
    }
}

}  // unnamed namespace

namespace rayx {

Tracer::Tracer(const api::DeviceConfig& deviceConfig) {
    const auto& device = deviceConfig.selectedDevice();

    RAYX_VERB << "creating tracer on device " << deviceConfig.selectedDeviceIndex() << " - type: " << api::toString(device.type)
              << ", name: " << device.name;

    m_impl = createTracerImpl(device);
}

common::Rays Tracer::trace(const api::Beamline& beamline, const api::TraceParams& traceParams) {
    const auto ir = detail::toIr(beamline, traceParams);
    return m_impl->trace(ir);
}

}  // namespace rayx
