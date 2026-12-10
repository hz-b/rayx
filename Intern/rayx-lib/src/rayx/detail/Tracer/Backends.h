#pragma once

#include <alpaka/alpaka.hpp>

#include "rayx/detail/Tracer/DeviceConfig.h"

// The backends of this build, as the single table that every backend dependent switch is
// generated from. The serial cpu backend is part of every build, the openmp one of every build
// that found OpenMP (see Extern/CMakeLists.txt).

#define RAYX_DETAIL_BACKEND_CPU_SERIAL(X) X(rayx::DeviceType::CpuSerial, alpaka::TagCpuSerial)

#if defined(RAYX_OPENMP_ENABLED)
#define RAYX_DETAIL_BACKEND_CPU_PARALLEL(X) X(rayx::DeviceType::CpuParallel, alpaka::TagCpuOmp2Blocks)
#else
#define RAYX_DETAIL_BACKEND_CPU_PARALLEL(X)
#endif

#if defined(RAYX_CUDA_ENABLED)
#define RAYX_DETAIL_BACKEND_CUDA(X) X(rayx::DeviceType::Cuda, alpaka::TagGpuCudaRt)
#else
#define RAYX_DETAIL_BACKEND_CUDA(X)
#endif

// X(deviceType, alpakaTag), ordered as in DeviceType
#define RAYX_DETAIL_FOR_EACH_COMPILED_BACKEND(X) \
    RAYX_DETAIL_BACKEND_CPU_SERIAL(X)            \
    RAYX_DETAIL_BACKEND_CPU_PARALLEL(X)          \
    RAYX_DETAIL_BACKEND_CUDA(X)
