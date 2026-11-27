#include "DeviceConfig.h"

#include <algorithm>
#include <alpaka/alpaka.hpp>
#include <stdexcept>

#include "Backends.h"
#include "Debug/Debug.h"
#include "Debug/Instrumentor.h"

namespace {

using rayx::api::DeviceType;
using rayx::detail::Device;

//////////////////////////////////////////////////////////////
// fetching
//////////////////////////////////////////////////////////////

template <typename AccTag>
void appendBackendDevices(std::vector<Device>& devices, DeviceType type) {
    // have to match the tracer, since the device properties depend on them
    using Dim = alpaka::DimInt<1>;
    using Idx = int32_t;

    using Acc      = alpaka::TagToAcc<AccTag, Dim, Idx>;
    using Platform = alpaka::Platform<Acc>;

    const auto platform   = Platform{};
    const auto numDevices = alpaka::getDevCount(platform);
    devices.reserve(devices.size() + numDevices);

    for (size_t i = 0; i < numDevices; ++i) {
        // a device can be counted and still be unusable, e.g. a gpu held exclusively by another process
        try {
            const auto dev   = alpaka::getDevByIdx(platform, i);
            const auto props = alpaka::getAccDevProps<Acc>(dev);

            devices.push_back(Device{
                .type          = type,
                .name          = alpaka::getName(dev),
                .platformIndex = static_cast<int>(i),
                .capacity      = static_cast<uint32_t>(props.m_multiProcessorCount),
            });
        } catch (const std::exception& e) {
            RAYX_WARN << "skipping unusable " << rayx::api::toString(type) << " device " << i << ": " << e.what();
        }
    }
}

std::vector<Device> fetchDevices(DeviceType fetchMask) {
    RAYX_PROFILE_SCOPE_STDOUT("fetchDevices");

    auto devices = std::vector<Device>();

    // calling into a backend is what loads its driver, so the mask has to gate the call itself
#define X(TYPE, TAG) \
    if (rayx::api::contains(fetchMask, TYPE)) appendBackendDevices<TAG>(devices, TYPE);
    RAYX_FOR_EACH_COMPILED_BACKEND(X)
#undef X

    return devices;
}

//////////////////////////////////////////////////////////////
// ranking
//////////////////////////////////////////////////////////////

// higher is better
int typeRank(DeviceType type) {
    switch (type) {
        case DeviceType::Cuda: return 2;
        case DeviceType::CpuParallel: return 1;
        default: return 0;  // CpuSerial
    }
}

// The backend has to decide before the capacity does: a 64 core cpu reports more multiprocessors
// than a gpu reports streaming multiprocessors, while still being the much slower device.
bool isBetterDevice(const Device& a, const Device& b) {
    if (typeRank(a.type) != typeRank(b.type)) return typeRank(a.type) > typeRank(b.type);
    return a.capacity > b.capacity;
}

// Reports whole groups rather than single backends, because the absence of a single backend is
// expected: of the two cpu backends, only one is ever part of a build.
void warnAboutMissingGroup(DeviceType group, const char* label, const std::vector<Device>& devices, DeviceType fetchMask) {
    if (!rayx::api::contains(fetchMask, group)) return;

    const auto found = std::ranges::any_of(devices, [group](const Device& device) { return rayx::api::contains(group, device.type); });
    if (found) return;

    if (rayx::api::contains(rayx::api::DeviceConfig::compiledDeviceTypes(), group))
        RAYX_WARN << "no " << label << " device was found on this machine";
    else
        RAYX_WARN << "this build has no " << label << " support";
}

void logDevices(const std::vector<Device>& devices, DeviceType fetchMask) {
    RAYX_LOG << "fetched device types: " << rayx::api::toString(fetchMask);
    RAYX_LOG << "number of available devices: " << devices.size();

    for (size_t i = 0; i < devices.size(); ++i) {
        const auto& device = devices[i];
        RAYX_LOG << "device " << i << " - type: " << rayx::api::toString(device.type) << ", name: " << device.name
                 << ", multiprocessors: " << device.capacity;
    }

    warnAboutMissingGroup(DeviceType::Cpu, "cpu", devices, fetchMask);
    warnAboutMissingGroup(DeviceType::Gpu, "gpu", devices, fetchMask);
}

}  // unnamed namespace

namespace rayx::api {

//////////////////////////////////////////////////////////////
// device type
//////////////////////////////////////////////////////////////

std::string toString(DeviceType mask) {
    auto names = std::vector<const char*>();

    if (contains(mask, DeviceType::CpuSerial)) names.push_back("CpuSerial");
    if (contains(mask, DeviceType::CpuParallel)) names.push_back("CpuParallel");
    if (contains(mask, DeviceType::Cuda)) names.push_back("Cuda");

    if (names.empty()) return "None";

    auto str = std::string(names[0]);
    for (size_t i = 1; i < names.size(); ++i) str += std::string(" | ") + names[i];
    return str;
}

//////////////////////////////////////////////////////////////
// device config
//////////////////////////////////////////////////////////////

DeviceType DeviceConfig::compiledDeviceTypes() {
    auto types = DeviceType::None;

#define X(TYPE, TAG) types = types | TYPE;
    RAYX_FOR_EACH_COMPILED_BACKEND(X)
#undef X

    return types;
}

DeviceType DeviceConfig::defaultDeviceType() { return DeviceType::All; }

void DeviceConfig::dumpDevices(DeviceType fetchMask) { logDevices(fetchDevices(fetchMask), fetchMask); }

DeviceConfig::DeviceConfig(DeviceType fetchMask) : m_devices(fetchDevices(fetchMask)), m_fetchMask(fetchMask), m_selectedDevice(0) {
    selectBestDevice();
}

DeviceConfig& DeviceConfig::selectDevice(size_t deviceIndex) {
    if (deviceIndex >= m_devices.size()) {
        logDevices(m_devices, m_fetchMask);
        RAYX_EXIT << "there is no device at index " << deviceIndex;
        return *this;  // keep the previous selection, in case RAYX_EXIT is configured to not terminate
    }

    m_selectedDevice = deviceIndex;
    return *this;
}

DeviceConfig& DeviceConfig::selectBestDevice(DeviceType mask) {
    auto bestIndex = m_devices.size();  // size() means 'nothing found yet'

    for (size_t i = 0; i < m_devices.size(); ++i) {
        if (!contains(mask, m_devices[i].type)) continue;
        if (bestIndex == m_devices.size() || isBetterDevice(m_devices[i], m_devices[bestIndex])) bestIndex = i;
    }

    if (bestIndex == m_devices.size()) {
        logDevices(m_devices, m_fetchMask);
        RAYX_EXIT << "found no device of type: " << toString(m_fetchMask & mask);
        return *this;  // keep the previous selection, in case RAYX_EXIT is configured to not terminate
    }

    m_selectedDevice = bestIndex;
    return *this;
}

}  // namespace rayx::api
