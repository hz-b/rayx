#pragma once

#include <alpaka/alpaka.hpp>

#include "rayx/Tracer/DeviceConfig.h"

// The backends of this build, as the single table that every backend dependent switch is
// generated from. Note that our cmake enables alpakas serial cpu backend only when OpenMP is
// unavailable, so the two cpu backends never coexist (see Extern/CMakeLists.txt).

#if defined(RAYX_OPENMP_ENABLED)
#define RAYX_DETAIL_BACKEND_CPU(X) X(rayx::DeviceType::CpuParallel, alpaka::TagCpuOmp2Blocks)
#else
#define RAYX_DETAIL_BACKEND_CPU(X) X(rayx::DeviceType::CpuSerial, alpaka::TagCpuSerial)
#endif

#if defined(RAYX_CUDA_ENABLED)
#define RAYX_DETAIL_BACKEND_CUDA(X) X(rayx::DeviceType::Cuda, alpaka::TagGpuCudaRt)
#else
#define RAYX_DETAIL_BACKEND_CUDA(X)
#endif

// X(deviceType, alpakaTag), ordered as in DeviceType
#define RAYX_DETAIL_FOR_EACH_COMPILED_BACKEND(X) \
    RAYX_DETAIL_BACKEND_CPU(X)                   \
    RAYX_DETAIL_BACKEND_CUDA(X)
