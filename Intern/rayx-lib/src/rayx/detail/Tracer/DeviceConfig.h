#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#include "rayx/detail/BuildConfig.h"
#include "rayx/detail/Io/Error.h"

namespace rayx {
class Tracer;
}  // namespace rayx

namespace rayx {

//////////////////////////////////////////////////////////////
// device type
//////////////////////////////////////////////////////////////

/**
 *  The compute backends that rays can be traced on, as a bit mask.
 *  A device is a backend together with the hardware it runs on, so the backend is part of a
 *  device's identity.
 */
enum class DeviceType : uint32_t {
    None = 0,

    CpuSerial   = 1 << 0,  ///< cpu, single threaded
    CpuParallel = 1 << 1,  ///< cpu, multi threaded
    Cuda        = 1 << 2,  ///< nvidia gpu

    Cpu = CpuSerial | CpuParallel,
    Gpu = Cuda,
    All = Cpu | Gpu,
};

constexpr DeviceType operator|(DeviceType a, DeviceType b) { return static_cast<DeviceType>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); }
constexpr DeviceType operator&(DeviceType a, DeviceType b) { return static_cast<DeviceType>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b)); }
constexpr DeviceType operator~(DeviceType a) { return static_cast<DeviceType>(~static_cast<uint32_t>(a) & static_cast<uint32_t>(DeviceType::All)); }

/// whether `haystack` holds at least one of the backends in `needles`
constexpr bool containsAnyOf(DeviceType haystack, DeviceType needles) { return (haystack & needles) != DeviceType::None; }

/// whether `haystack` holds every backend in `needles`. same as containsAnyOf for a single backend, but not for a group
/// like DeviceType::Cpu
constexpr bool containsAllOf(DeviceType haystack, DeviceType needles) { return (haystack & needles) == needles; }

/// the backends in `mask`, e.g. "CpuParallel | Cuda"
RAYX_API std::ostream& operator<<(std::ostream& os, DeviceType mask);

}  // namespace rayx

namespace rayx::detail {

//////////////////////////////////////////////////////////////
// device
//////////////////////////////////////////////////////////////

/**
 *  A device that rays can be traced on, as the tracer needs it. Devices are addressed by their
 *  index in a DeviceConfig, see DeviceConfig.
 */
struct Device {
    DeviceType type;
    std::string name;
    int platformIndex;  ///< index of this device within its own backend
    uint32_t capacity;  ///< number of multiprocessors: streaming multiprocessors on a gpu, hardware threads on a cpu
};

inline std::ostream& operator<<(std::ostream& os, const Device& device) {
    return os << "type: " << device.type << ", name: " << device.name << ", multiprocessors: " << device.capacity;
}

}  // namespace rayx::detail

namespace rayx {

//////////////////////////////////////////////////////////////
// device config
//////////////////////////////////////////////////////////////

/**
 *  The available devices, and the one device that rays are traced on.
 *
 *      auto tracer = Tracer(DeviceConfig());                                 // the best available device
 *      auto tracer = Tracer(DeviceConfig(DeviceType::Cpu));                  // the best cpu device
 *      auto tracer = Tracer(DeviceConfig(DeviceType::Cpu).selectDevice(1));  // a specific cpu device
 *
 *  Devices are only fetched for the backends in the fetch mask, and backends outside of it are
 *  never called into. A mask without Cuda therefore never loads the cuda driver, which keeps
 *  startup short.
 *
 *  Since the fetch mask decides which devices are listed, it also decides the index that each of
 *  them is addressed by. Indices of configs fetched with different masks are unrelated, so an
 *  index is only meaningful together with the mask it was listed with (see dumpDevices()).
 */
class RAYX_API DeviceConfig {
  public:
    /// the backends that this build supports. there is never a device of a type outside of this mask.
    static DeviceType compiledDeviceTypes();

    /**
     *  the fetch mask that is used when none is given: every backend. machines without a usable
     *  gpu fall back to the cpu on their own.
     */
    static DeviceType defaultDeviceType();

    /**
     *  log every device of `fetchMask`, along with the index it is addressed by. the lines are
     *  verbose diagnostics, so they only appear once the application called setLogVerboseEnabled(true).
     */
    static void dumpDevices(DeviceType fetchMask = defaultDeviceType());

    /**
     *  fetch the devices of `fetchMask` and select the best of them.
     *  throws InvalidInputError, if the mask yields no device.
     */
    explicit DeviceConfig(DeviceType fetchMask = defaultDeviceType());

    /// the mask that the devices were fetched with
    DeviceType fetchMask() const { return m_fetchMask; }

    /**
     *  number of fetched devices. they are indexed from 0 to deviceCount() - 1, in the order the
     *  backends are listed in DeviceType.
     */
    size_t deviceCount() const { return m_devices.size(); }

    /**
     *  name of the hardware behind the device at `index`.
     *  throws InvalidInputError, if there is no device at `index`.
     */
    const std::string& deviceName(size_t index) const { return deviceAt(index).name; }

    /**
     *  backend of the device at `index`.
     *  throws InvalidInputError, if there is no device at `index`.
     */
    DeviceType deviceType(size_t index) const { return deviceAt(index).type; }

    /// index of the device that rays are traced on. there is always exactly one.
    size_t selectedDeviceIndex() const { return m_selectedDevice; }

    /**
     *  select the device at index `deviceIndex`.
     *  throws InvalidInputError, if there is no such device. the previous selection is kept.
     */
    DeviceConfig& selectDevice(size_t deviceIndex);

    /**
     *  select the most capable device of `mask`: a gpu beats a cpu, a multi threaded cpu beats a
     *  single threaded one, and the number of multiprocessors breaks the tie.
     *  throws InvalidInputError, if the mask yields no device. the previous selection is kept.
     */
    DeviceConfig& selectBestDevice(DeviceType mask = DeviceType::All);

  private:
    const detail::Device& deviceAt(size_t index) const {
        if (index >= m_devices.size())
            throw InvalidInputError() << "there is no device at index " << index << ": this config has " << m_devices.size()
                                      << " devices, fetched with mask " << m_fetchMask;
        return m_devices[index];
    }

    // the tracer is the only one that needs the device itself, to open it on its backend
    friend class rayx::Tracer;
    const detail::Device& selectedDevice() const { return m_devices[m_selectedDevice]; }  // there is always exactly one

    std::vector<detail::Device> m_devices;
    DeviceType m_fetchMask;
    size_t m_selectedDevice;
};

}  // namespace rayx
