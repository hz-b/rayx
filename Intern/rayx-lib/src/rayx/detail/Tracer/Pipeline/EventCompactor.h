/**
 *  @file
 *  @brief Stage 3 of the pipeline: moving the events of one batch to the front of a buffer, so they can be copied out
 *  in one piece.
 *
 *  Owns its buffers like every stage, see RayGenerator.h.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <numeric>
#include <utility>

#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Tracer/Pipeline/Batch.h"
#include "rayx/detail/Tracer/Pipeline/Device.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

/// moves every flagged element of src to its dense position in dst, which is given by the prefix sum of the flags
struct ScatterCompactKernel {
    template <typename Acc, typename T>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, T* __restrict dst, const T* __restrict src, const int* __restrict prefixSum,
                                  const bool* __restrict flags, const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n && flags[gid]) dst[prefixSum[gid]] = src[gid];
    }
};

/// moves the events of one batch to the front of a buffer, so they can be copied out in one piece
template <typename Acc>
class EventCompactor {
  public:
    EventCompactor(TraceQueue<Acc> q, alpaka::DevCpu devHost, alpaka::Dev<Acc> devAcc)
        : q(std::move(q)), devHost(std::move(devHost)), devAcc(std::move(devAcc)) {}

    DenseEvents compact(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const SparseEvents& events) {
        const auto n = batchIn.eventsCapacity;

        // the prefix sum of the store flags is the dense position of every event. // TODO: scan on the device
        allocOptBufHost(devHost, h_eventStoreFlags, n);
        allocOptBufHost(devHost, h_eventStoreFlagsPrefixSum, n);
        auto* const h_flags     = alpaka::getPtrNative(*h_eventStoreFlags);
        auto* const h_prefixSum = alpaka::getPtrNative(*h_eventStoreFlagsPrefixSum);
        // the queue is blocking, so the flags have arrived once the copy returns. // TODO: wait() once it is not
        alpaka::memcpy(q, *h_eventStoreFlags, alpaka::createView(devAcc, events.eventStoreFlags, n), n);
        std::exclusive_scan(h_flags, h_flags + n, h_prefixSum, 0);
        // the exclusive scan does not account for the last flag, so it is added here to get the total count
        const auto numEvents = h_prefixSum[n - 1] + (h_flags[n - 1] ? 1 : 0);

        RAYX_VERB << "recorded " << numEvents << " event(s) of the " << n << " this batch could hold";

        allocOptBuf(q, d_eventStoreFlagsPrefixSum, n);
        alpaka::memcpy(q, *d_eventStoreFlagsPrefixSum, *h_eventStoreFlagsPrefixSum, n);
        allocRaysBuf(q, d_eventsCompact, n, core.attrRecordMask);
        const auto compact = createView(d_eventsCompact);

        auto execKernel = [&]<typename T>(T* const dst, const T* const src) {
            execWithValidWorkDiv<Acc>(devAcc, q, n, ScatterCompactKernel{}, dst, src, alpaka::getPtrNative(*d_eventStoreFlagsPrefixSum),
                                      events.eventStoreFlags, n);
        };

#define X(snake, upper_snake, camel, pascal, type) \
    if (containsAnyOf(core.attrRecordMask, RayAttrMask::pascal)) execKernel(compact.camel, events.events.camel);
        RAYX_RAY_ATTRS(X)
#undef X

        return DenseEvents{
            .events    = compact,
            .numEvents = numEvents,
        };
    }

  private:
    TraceQueue<Acc> q;
    alpaka::DevCpu devHost;
    alpaka::Dev<Acc> devAcc;

    RaysBuf<Acc> d_eventsCompact;
    OptBuf<Acc, int> d_eventStoreFlagsPrefixSum;
    OptBufHost<bool> h_eventStoreFlags;
    OptBufHost<int> h_eventStoreFlagsPrefixSum;
};

}  // namespace rayx::detail
