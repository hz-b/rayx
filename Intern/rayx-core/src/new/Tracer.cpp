#include "Tracer.h"

#include <algorithm>

#include "TracerImpl.h"

namespace {

using DeviceType  = rayx::api::DeviceConfig::DeviceType;
using DeviceIndex = rayx::api::DeviceConfig::Device::Index;

inline std::shared_ptr<rayx::detail::TracerImpl> createTracerImpl(DeviceType deviceType, DeviceIndex deviceIndex) {
    switch (deviceType) {
        case DeviceType::GpuCuda:
#if defined(RAYX_CUDA_ENABLED)
            return std::make_shared<rayx::detail::MegaKernelTracer<alpaka::TagGpuCudaRt>>(deviceIndex);
#else
            RAYX_EXIT << "Failed to create Tracer with Cuda backend. Cuda was disabled during build.";
            return nullptr;
#endif
        default:  // case DeviceType::Cpu
#if defined(RAYX_OPENMP_ENABLED)
            using TagCpu = alpaka::TagCpuOmp2Blocks;
#else
            RAYX_WARN << "warning: Failed to create Tracer with OpenMP backend. OpenMP was disabled during build. The Tracer will fallback to "
                         "executing on a single thread.";
            using TagCpu = alpaka::TagCpuSerial;
#endif
            return std::make_shared<rayx::detail::MegaKernelTracer<TagCpu>>(deviceIndex);
    }
}

}  // unnamed namespace

namespace rayx {

Tracer::Tracer(const DeviceConfig& deviceConfig) {
    if (deviceConfig.enabledDevicesCount() != 1) RAYX_EXIT << "The number of selected devices must be exactly 1!";

    for (const auto& device : deviceConfig.devices) {
        if (device.enable) {
            RAYX_VERB << "Creating tracer with device: " << device.name;
            m_impl = createTracerImpl(device.type, device.index);
            break;
        }
    }
}

rayx::common::Rays Tracer::trace(const rayx::api::Beamline& beamline, const rayx::api::TraceParams& traceParams) {
    const auto ir = detail::toIr(beamline, traceParams);
    return m_impl->trace(ir);
}

}  // namespace rayx
