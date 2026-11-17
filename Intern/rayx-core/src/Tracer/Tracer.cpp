#include "Tracer.h"

#include <algorithm>

#include "MegaKernelTracer.h"

namespace {

using DeviceType  = rayx::DeviceConfig::DeviceType;
using DeviceIndex = rayx::DeviceConfig::Device::Index;

inline std::shared_ptr<rayx::DeviceTracer> createDeviceTracer(DeviceType deviceType, DeviceIndex deviceIndex) {
    switch (deviceType) {
        case DeviceType::GpuCuda:
#if defined(RAYX_CUDA_ENABLED)
            return std::make_shared<rayx::MegaKernelTracer<alpaka::TagGpuCudaRt>>(deviceIndex);
#else
            RAYX_EXIT << "Failed to create Tracer with Cuda device. Cuda was disabled during build.";
            return nullptr;
#endif
        default:  // case DeviceType::Cpu
#if defined(RAYX_OPENMP_ENABLED)
            using TagCpu = alpaka::TagCpuOmp2Blocks;
#else
            RAYX_WARN << "warning: rayx-core was compiled without OpenMP. The CPU tracer will run in a single thread.";
            using TagCpu = alpaka::TagCpuSerial;
#endif
            return std::make_shared<rayx::MegaKernelTracer<TagCpu>>(deviceIndex);
    }
}

int defaultNonSequentialMaxEvents(int numObjects) { return numObjects * 2 + 8; }
int traceModeMaxEvents(TraceModeSequential traceMode, int numObjects) { return numObjects; }
int traceModeMaxEvents(TraceModeNonSequential traceMode, int numObjects) {
    return traceMode.maxEvents ? *traceMode.maxEvents : defaultNonSequentialMaxEvents(numObjects);
}
int traceModeMaxEvents(TraceMode traceMode, int numObjects) {
    return std::visit([&](auto mode) { return traceModeMaxEvents(mode, numObjects); }, traceMode);
}

}  // unnamed namespace

namespace rayx {

Tracer::Tracer(const DeviceConfig& deviceConfig) {
    if (deviceConfig.enabledDevicesCount() != 1) RAYX_EXIT << "The number of selected devices must be exactly 1!";

    for (const auto& device : deviceConfig.devices) {
        if (device.enable) {
            RAYX_VERB << "Creating tracer with device: " << device.name;
            m_deviceTracer = createDeviceTracer(device.type, device.index);
            break;
        }
    }
}

Rays Tracer::trace(const model0::Beamline& beamline, const model0::TraceParams& traceParams) {
    const auto sequential = std::holds_alternative<model0::TraceModeSequential>(traceParams.traceMode);
    const auto maxEvents = traceModeMaxEvents(traceParams.traceMode, beamline.objects.size());
    const auto maxBatchSize = traceParams.maxBatchSize ? *traceParams.maxBatchSize : DEFAULT_BATCH_SIZE;

    return m_deviceTracer->trace(
        beamline,
        traceParams.seed,
        sequential,
        maxEvents,
        traceParams.objectRecordMask,
        traceParams.attrRecordMask,
        maxBatchSize
    );
}

}  // namespace rayx
