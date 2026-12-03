/**
 *  @file
 *  @brief Tracing one ray through the beamline. Ported from old/Shader/Trace.h.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Tracer/Kernel/InvocationState.h"

namespace rayx::detail::kernel {

/// traces a ray, visiting the elements in index order and stopping at the first miss
ALPAKA_FN_ACC void traceSequential(int gid, const TraceKernelConstState& __restrict constState, TraceKernelMutableState& __restrict mutableState);

/// traces a ray, at each step finding the nearest element it collides with
ALPAKA_FN_ACC void traceNonSequential(int gid, const TraceKernelConstState& __restrict constState,
                                      TraceKernelMutableState& __restrict mutableState);

}  // namespace rayx::detail::kernel
