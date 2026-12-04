#pragma once

#include <algorithm>
#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "rayx/Io/Error.h"
#include "rayx/Tracer/ITracerImpl.h"
#include "rayx/Io/Logging.h"
#include "rayx/Tracer/model_ir_to_core.h"
#include "rayx/Tracer/Kernel/Elements/InvocationState.h"
#include "rayx/Tracer/Kernel/RecordEvent.h"
#include "rayx/Tracer/Kernel/Elements/Trace.h"

namespace rayx::detail {

namespace {

//////////////////////////////////////////////////////////////
// buffers
//////////////////////////////////////////////////////////////

// TODO: make non-blocking
template <typename Acc>
using TraceQueue = alpaka::Queue<Acc, alpaka::Blocking>;

template <typename Acc, typename T>
using OptBuf = std::optional<alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>>;
template <typename T>
using OptBufHost = std::optional<alpaka::Buf<alpaka::DevCpu, T, alpaka::DimInt<1>, int32_t>>;

template <typename Acc>
struct RaysBuf {
#define X(snake, upper_snake, camel, pascal, type) OptBuf<Acc, type> camel;
    RAYX_RAY_ATTRS(X)
#undef X
};


int nextPowerOfTwo(const int value) { return static_cast<int>(glm::pow(2, glm::ceil(glm::log(value) / glm::log(2)))); }

template <typename Queue, typename Buf>
void allocOptBuf(Queue& q, std::optional<Buf>& buf, const int size) {
    using Elem = alpaka::Elem<Buf>;
    using Idx  = alpaka::Idx<Buf>;

    const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
    if (shouldAlloc) buf = alpaka::allocAsyncBufIfSupported<Elem, Idx>(q, nextPowerOfTwo(size));
}

template <typename Buf>
void allocOptBufHost(alpaka::DevCpu devHost, std::optional<Buf>& buf, const int size) {
    using Elem = alpaka::Elem<Buf>;
    using Idx  = alpaka::Idx<Buf>;

    const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
    if (shouldAlloc) buf = alpaka::allocBuf<Elem, Idx>(devHost, nextPowerOfTwo(size));
}

template <typename Queue, typename Acc>
void allocRaysBuf(Queue& q, RaysBuf<Acc>& rays, const int size, RayAttrMask attrRecordMask) {
#define X(snake, upper_snake, camel, pascal, type) \
    if (containsAnyOf(attrRecordMask, RayAttrMask::pascal)) allocOptBuf(q, rays.camel, size);
    RAYX_RAY_ATTRS(X)
#undef X
}

template <typename Acc>
RaysView createView(RaysBuf<Acc>& raysBuf) {
    RaysView view;
#define X(snake, upper_snake, camel, pascal, type) view.camel = raysBuf.camel ? alpaka::getPtrNative(*raysBuf.camel) : nullptr;
    RAYX_RAY_ATTRS(X)
#undef X
    return view;
}

//////////////////////////////////////////////////////////////
// kernels
//////////////////////////////////////////////////////////////

/// moves every flagged element of src to its dense position in dst, which is given by the prefix sum of the flags
struct ScatterCompactKernel {
    template <typename Acc, typename T>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, T* __restrict dst, const T* __restrict src, const int* __restrict prefixSum,
                                  const bool* __restrict flags, const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n && flags[gid]) dst[prefixSum[gid]] = src[gid];
    }
};

struct GenerateRaysKernel {
    template <typename Acc>
    // TODO: drop the [[maybe_unused]] once genRay is called again
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, [[maybe_unused]] RaysView dstRays, [[maybe_unused]] const int startIndexSource,
                                  const int startIndexGlobal, const int numRaysTotal, const uint64_t seed, [[maybe_unused]] const int sourceObjectId,
                                  [[maybe_unused]] const model_core::Source* __restrict source, const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) {
            // the ray path index is unique across all sources and batches, so the rng does not depend on the batch size
            const auto rayPathIndex = startIndexGlobal + gid;
            [[maybe_unused]] auto rand = Rand(rayPathIndex, numRaysTotal, seed);
            // TODO: ray generation is not ported yet; RayGenerator::generate throws before launching this kernel.
            // model_core::Source is a variant, Sources.h must provide a genRay() that visits it.
            // TODO: decide which index genRay gets. ProductSource needs the index within its source to pick its
            // combination, while the rng above needs the index across all sources
            // const auto ray = source->genRay(startIndexSource + gid, sourceObjectId, rand);
            // kernel::storeRay(gid, dstRays, ray);
        }
    }
};

struct TraceSequentialKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, const TraceKernelConstState constState, TraceKernelMutableState mutableState,
                                  const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) kernel::traceSequential(gid, constState, mutableState);
    }
};

template <typename Acc, typename DevAcc, typename Queue, typename Kernel, typename... Args>
void execWithValidWorkDiv(DevAcc devAcc, Queue q, const int numElements, const Kernel& kernel, Args&&... args) {
    const auto conf = alpaka::KernelCfg<Acc>{
        .gridElemExtent                        = numElements,
        .threadElemExtent                      = 1,
        .blockThreadMustDivideGridThreadExtent = false,
    };

    const auto workDiv = alpaka::getValidWorkDiv(conf, devAcc, kernel, std::forward<Args>(args)...);
    alpaka::exec<Acc>(q, workDiv, kernel, std::forward<Args>(args)...);
}

//////////////////////////////////////////////////////////////
// what the stages hand to each other
//////////////////////////////////////////////////////////////

/**
 *  The event slots of one ray are `eventsGridStride` apart, so the k-th events of all rays form a row (see
 *  getRecordIndex). Rows start at a multiple of this many slots: 32 slots are 128 bytes for the narrowest attribute
 *  (4 bytes) and more for the others, so a warp's stores into a row begin on a cache line and touch no extra 32 byte
 *  sector. That is what matters, not the warp size: a 128 byte line also covers AMD's wave64, whose 64 consecutive
 *  slots start at a multiple of 64 within the row. On the cpu the padding changes nothing and costs at most 31 slots
 *  per row.
 */
constexpr int EVENT_ROW_ALIGNMENT = 32;

struct BatchIn {
    int startIndexSource;
    int startIndexGlobal;
    int numRays;
    int eventsGridStride;  ///< numRays rounded up to EVENT_ROW_ALIGNMENT; the only stride the event buffer is laid out with
    int eventsCapacity;    ///< eventsGridStride * maxEvents; the slots beyond numRays in each row stay empty
    int sourceObjectId;
    const model_core::Source* source;  // points into core.sources, which resides on the device
};

/**
 *  the events of one batch as the trace kernels leave them: scattered over the event slots of the rays, with one
 *  flag per slot telling whether it holds an event
 */
struct SparseEvents {
    RaysView events;
    bool* eventStoreFlags;
};

/// the events of one batch, moved to the front of the buffer. only the first numEvents entries hold events
struct DenseEvents {
    RaysView events;
    int numEvents;
};

template <typename Acc>
std::vector<BatchIn> createBatches(const model_core::TraceParams<Acc>& core) {
    std::vector<BatchIn> batches;
    auto startIndexGlobal = 0;

    for (int sourceIndex = 0; sourceIndex < core.numSources; ++sourceIndex) {
        const auto* source          = alpaka::getPtrNative(core.sources) + sourceIndex;
        const auto numRaysSource    = core.sourceNumRays[sourceIndex];
        const auto numBatchesSource = (numRaysSource + core.maxBatchSize - 1) / core.maxBatchSize;

        for (int batchIndex = 0; batchIndex < numBatchesSource; ++batchIndex) {
            const auto startIndexSource = batchIndex * core.maxBatchSize;
            const auto numRaysBatch     = std::min(core.maxBatchSize, numRaysSource - startIndexSource);
            const auto eventsGridStride = (numRaysBatch + EVENT_ROW_ALIGNMENT - 1) / EVENT_ROW_ALIGNMENT * EVENT_ROW_ALIGNMENT;

            batches.push_back(BatchIn{
                .startIndexSource = startIndexSource,
                .startIndexGlobal = startIndexGlobal,
                .numRays          = numRaysBatch,
                .eventsGridStride = eventsGridStride,
                .eventsCapacity   = eventsGridStride * core.maxEvents,
                .sourceObjectId   = core.sourceObjectIds[sourceIndex],
                .source           = source,
            });

            startIndexGlobal += numRaysBatch;
        }
    }

    return batches;
}

//////////////////////////////////////////////////////////////
// stages
//////////////////////////////////////////////////////////////

/*
 *  every stage owns the buffers it fills, so they are reused across batches and across invocations of trace(), and
 *  no stage can reach a buffer of another stage. what leaves a stage is a view of its buffers, which stays valid
 *  until the stage runs again.
 */

/// generates the rays of one batch from its source
template <typename Acc>
class RayGenerator {
  public:
    RayGenerator(TraceQueue<Acc> q, alpaka::Dev<Acc> devAcc) : q(std::move(q)), devAcc(std::move(devAcc)) {}

    RaysView generate(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const int numRaysTotal) {
        // TODO: remove once GenerateRaysKernel has a genRay to call
        throw UnimplementedError() << "ray generation";

        allocRaysBuf(q, d_rays, batchIn.numRays, RayAttrMask::All);
        const auto rays = createView(d_rays);

        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, GenerateRaysKernel{}, rays, batchIn.startIndexSource, batchIn.startIndexGlobal,
                                  numRaysTotal, core.seed, batchIn.sourceObjectId, batchIn.source, batchIn.numRays);

        return rays;
    }

  private:
    TraceQueue<Acc> q;
    alpaka::Dev<Acc> devAcc;

    RaysBuf<Acc> d_rays;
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

        if (core.sequential)
            traceSequentialBatch(core, batchIn, rays, events);
        else
            traceNonSequentialBatch(core, batchIn, rays, events);

        return events;
    }

  private:
    void traceSequentialBatch(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const RaysView rays, const SparseEvents& events) {
        const auto constState = TraceKernelConstState{
            .maxEvents                = core.maxEvents,
            .rays                     = rays,
            .objectTransforms         = alpaka::getPtrNative(core.transforms),
            .numObjects               = core.numObjects,
            .surfaceElementGeometries = alpaka::getPtrNative(core.surfaceElementGeometries),
            .surfaceElementBehaviors  = alpaka::getPtrNative(core.surfaceElementBehaviors),
            .surfaceElementObjectIds  = alpaka::getPtrNative(core.surfaceElementObjectIds),
            .numSurfaceElements       = core.numSurfaceElements,
            .source                   = batchIn.source,
            .materials                = core.materials,  // model_core::MaterialTable holds device pointers already
            .objectRecordMask         = alpaka::getPtrNative(core.objectRecordMask),
            .attrRecordMask           = core.attrRecordMask,
            .outputEventsGridStride   = batchIn.eventsGridStride,
        };

        auto mutableState = TraceKernelMutableState{
            .events          = events.events,
            .eventStoreFlags = events.eventStoreFlags,
        };

        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, TraceSequentialKernel{}, constState, mutableState, batchIn.numRays);
    }

    void traceNonSequentialBatch(const model_core::TraceParams<Acc>&, const BatchIn&, const RaysView, const SparseEvents&) {
        // TODO: implement
        throw UnimplementedError() << "non-sequential tracing, trace with TraceModeSequential instead";
    }

    TraceQueue<Acc> q;
    alpaka::Dev<Acc> devAcc;

    RaysBuf<Acc> d_events;
    OptBuf<Acc, bool> d_eventStoreFlags;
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

}  // unnamed namespace

/// orchastrates the stages to trace a beamline and collect the events
template <typename AccTag>
class TracerImpl : public ITracerImpl {
  public:
    using Acc     = alpaka::TagToAcc<AccTag, alpaka::DimInt<1>, int32_t>;
    using DevHost = alpaka::DevCpu;
    using DevAcc  = alpaka::Dev<Acc>;
    using Queue   = TraceQueue<Acc>;

    TracerImpl(int deviceIndex)
        : devHost(alpaka::getDevByIdx(alpaka::PlatformCpu{}, 0)),
          devAcc(alpaka::getDevByIdx(alpaka::Platform<Acc>{}, deviceIndex)),
          q(devAcc),
          rayGenerator(q, devAcc),
          batchTracer(q, devAcc),
          eventCompactor(q, devHost, devAcc) {}

    rayx::Rays trace(const model_ir::Beamline& beamline, const rayx::TraceParams& traceParams) override {
        auto core = toCore<Acc>(q, devHost, devAcc, beamline, traceParams);

        RAYX_VERB << "tracing " << (core.sequential ? "sequentially" : "non-sequentially") << " through " << core.numObjects
                  << " object(s): " << core.numSources << " source(s) and " << core.numSurfaceElements << " surface element(s)";
        RAYX_VERB << "at most " << core.maxEvents << " event(s) per ray and " << core.maxBatchSize << " ray(s) per batch, seed " << core.seed;
        RAYX_VERB << "recording ray attributes: " << core.attrRecordMask;

        auto numRaysTotal = std::accumulate(core.sourceNumRays.begin(), core.sourceNumRays.end(), 0);
        if (numRaysTotal == 0) {
            RAYX_VERB << "no source generates a ray, nothing to trace";
            return rayx::Rays{};
        }

        const auto batches  = createBatches(core);
        auto events         = rayx::Rays();
        auto numEventsTotal = 0;

        for (size_t batchIndex = 0; batchIndex < batches.size(); ++batchIndex) {
            const auto& batchIn = batches[batchIndex];

            RAYX_VERB << "batch " << (batchIndex + 1) << "/" << batches.size() << ": ray " << batchIn.startIndexSource << " to "
                      << (batchIn.startIndexSource + batchIn.numRays - 1) << " of source object " << batchIn.sourceObjectId << ", room for "
                      << batchIn.eventsCapacity << " event(s)";

            // generate rays from source
            const auto rays = rayGenerator.generate(core, batchIn, numRaysTotal);

            // trace rays through elements
            const auto sparseEvents = batchTracer.trace(core, batchIn, rays);

            // make events dense
            const auto denseEvents = eventCompactor.compact(core, batchIn, sparseEvents);

            // collect events
            collectEvents(core, denseEvents, events);
            numEventsTotal += denseEvents.numEvents;
        }

        RAYX_VERB << "traced " << numRaysTotal << " ray(s) in " << batches.size() << " batch(es), recording " << numEventsTotal << " event(s)";

        return events;
    }

  private:
    void collectEvents(const model_core::TraceParams<Acc>& core, const DenseEvents& dense, rayx::Rays& events) {
        if (dense.numEvents == 0) return;

#define X(snake, upper_snake, camel, pascal, type)                                                    \
    if (containsAnyOf(core.attrRecordMask, RayAttrMask::pascal)) {                                              \
        const auto offset = events.camel.size();                                                      \
        events.camel.resize(offset + dense.numEvents);                                                \
        alpaka::memcpy(q, alpaka::createView(devHost, events.camel.data() + offset, dense.numEvents), \
                       alpaka::createView(devAcc, dense.events.camel, dense.numEvents));              \
    }
        RAYX_RAY_ATTRS(X)
#undef X
    }

    DevHost devHost;
    DevAcc devAcc;
    Queue q;

    // the stages share the queue; each one keeps its own buffers
    RayGenerator<Acc> rayGenerator;
    BatchTracer<Acc> batchTracer;
    EventCompactor<Acc> eventCompactor;
};

}  // namespace rayx::detail
