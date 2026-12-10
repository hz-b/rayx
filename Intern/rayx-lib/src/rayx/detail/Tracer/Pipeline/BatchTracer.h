/**
 *  @file
 *  @brief Stage 2 of the pipeline: tracing the rays of one batch through the elements and recording their events.
 *
 *  Owns its buffers like every stage, see RayGenerator.h.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <utility>

#include "rayx/detail/Tracer/Kernel/Elements/InvocationState.h"
#include "rayx/detail/Tracer/Kernel/Elements/Trace.h"
#include "rayx/detail/Tracer/Pipeline/Batch.h"
#include "rayx/detail/Tracer/Pipeline/Device.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

struct TraceSequentialKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, const TraceKernelConstState constState, TraceKernelMutableState mutableState,
                                  const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) kernel::traceSequential(gid, constState, mutableState);
    }
};

struct TraceNonSequentialKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, const TraceKernelConstState constState, TraceKernelMutableState mutableState,
                                  const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) kernel::traceNonSequential(gid, constState, mutableState);
    }
};

/// traces the rays of one batch through the elements and records their events
template <typename Acc>
class BatchTracer {
  public:
    BatchTracer(TraceQueue<Acc> q, alpaka::Dev<Acc> devAcc) : q(std::move(q)), devAcc(std::move(devAcc)) {}

    SparseEvents trace(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const RaysView rays) {
        allocRaysBuf(q, d_events, batchIn.eventsCapacity, core.attrRecordMask);
        allocOptBuf(q, d_eventStoreFlags, batchIn.eventsCapacity);
        // the event attributes stay uninitialized, the flags tell which of them the kernel has written
        alpaka::memset(q, *d_eventStoreFlags, 0, batchIn.eventsCapacity);

        const auto events = SparseEvents{
            .events          = createView(d_events),
            .eventStoreFlags = alpaka::getPtrNative(*d_eventStoreFlags),
        };

        const auto constState   = kernelConstState(core, batchIn, rays);
        auto mutableState       = TraceKernelMutableState{
                  .events          = events.events,
                  .eventStoreFlags = events.eventStoreFlags,
        };

        if (core.sequential)
            execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, TraceSequentialKernel{}, constState, mutableState, batchIn.numRays);
        else
            execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, TraceNonSequentialKernel{}, constState, mutableState, batchIn.numRays);

        return events;
    }

  private:
    static TraceKernelConstState kernelConstState(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const RaysView rays) {
        return TraceKernelConstState{
            .maxEvents                = core.maxEvents,
            .rays                     = rays,
            .objectTransforms         = alpaka::getPtrNative(core.transforms),
            .numObjects               = core.numObjects,
            .surfaceElementGeometries = alpaka::getPtrNative(core.surfaceElementGeometries),
            .surfaceElementBehaviors  = alpaka::getPtrNative(core.surfaceElementBehaviors),
            .surfaceElementObjectIds  = alpaka::getPtrNative(core.surfaceElementObjectIds),
            .numSurfaceElements       = core.numSurfaceElements,
            .materials                = core.materials,  // model_core::MaterialTable holds device pointers already
            .objectRecordMask         = alpaka::getPtrNative(core.objectRecordMask),
            .attrRecordMask           = core.attrRecordMask,
            .outputEventsGridStride   = batchIn.eventsGridStride,
        };
    }

    TraceQueue<Acc> q;
    alpaka::Dev<Acc> devAcc;

    RaysBuf<Acc> d_events;
    OptBuf<Acc, bool> d_eventStoreFlags;
};

}  // namespace rayx::detail
