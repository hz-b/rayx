/**
 *  @file
 *  @brief The backends a test runs on: every backend this build has, that has a device on this machine.
 *
 *      class Pipeline_Batching : public testing::TestWithParam<rayx::DeviceType> {};
 *      INSTANTIATE_TEST_SUITE_P(, Pipeline_Batching, testing::ValuesIn(rayx::test::backends()), rayx::test::backendName);
 */

#pragma once

#include <gtest/gtest.h>

#include <cctype>
#include <sstream>
#include <string>
#include <vector>

#include "rayx/detail/Tracer/DeviceConfig.h"

namespace rayx::test {

/// the compiled backends that have a device here; a cuda build on a machine without a gpu runs on the cpu only
inline std::vector<DeviceType> backends() {
    std::vector<DeviceType> result;
    for (const auto type : {DeviceType::CpuSerial, DeviceType::CpuParallel, DeviceType::Cuda}) {
        if (!containsAnyOf(DeviceConfig::compiledDeviceTypes(), type)) continue;
        try {
            DeviceConfig{type};
            result.push_back(type);
        } catch (const std::exception&) {
            // compiled, but no device of this type on this machine
        }
    }
    return result;
}

/// a test name suffix for a backend, e.g. CpuParallel
inline std::string backendName(const testing::TestParamInfo<DeviceType>& info) {
    std::ostringstream os;
    os << info.param;
    std::string name;
    for (const char c : os.str())
        if (std::isalnum(static_cast<unsigned char>(c))) name += c;
    return name;
}

}  // namespace rayx::test
