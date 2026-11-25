#pragma once

#include <algorithm>
#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "ITracerImpl.h"
#include "SequentialElements.h"
#include "Sources.h"
#include "model_common.h"
#include "model_core.h"
#include "model_ir.h"
#include "model_ir_to_core.h"

namespace rayx::detail {

namespace {

struct RaysView {
#define X(snake, upper_snake, camel, pascal, type) type* camel;
    RAYX_RAY_ATTRS(X)
#undef X
};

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
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, RaysView dstRays, const int startIndexSource, const int startIndexGlobal,
                                  const int numRaysTotal, const uint64_t seed, const int sourceObjectId, const core::Source* __restrict source,
                                  const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) {
            // the ray path index is unique across all sources and batches, so the rng does not depend on the batch size
            const auto rayPathIndex = startIndexGlobal + gid;
            auto rand               = Rand(rayPathIndex, numRaysTotal, seed);
            // TODO: core::Source is a variant, Sources.h must provide a genRay() that visits it
            // TODO: decide which index genRay gets. ProductSource needs the index within its source to pick its
            // combination, while the rng above needs the index across all sources
            const auto ray = source->genRay(startIndexSource + gid, sourceObjectId, rand);
            storeRay(gid, dstRays, ray);
        }
    }
};

struct TraceSequentialKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, const TraceKernelConstState constState, TraceKernelMutableState mutableState,
                                  const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) traceSequential(gid, constState, mutableState);
    }
};

int nextPowerOfTwo(const int value) { return static_cast<int>(glm::pow(2, glm::ceil(glm::log(value) / glm::log(2)))); }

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

}  // namespace

/// manages ray generation from sources and tracing those rays through elements
template <typename AccTag>
class TracerImpl : public ITracerImpl {
  public:
    using Acc     = alpaka::TagToAcc<AccTag, alpaka::DimInt<1>, int32_t>;
    using DevHost = alpaka::DevCpu;
    using DevAcc  = alpaka::Dev<Acc>;
    using Queue   = alpaka::Queue<Acc, alpaka::Blocking>;  // TODO: make non-blocking

    TracerImpl(int deviceIndex)
        : devHost(alpaka::getDevByIdx(alpaka::PlatformCpu{}, 0)), devAcc(alpaka::getDevByIdx(alpaka::Platform<Acc>{}, deviceIndex)), q(devAcc) {}

    // TODO: ITracerImpl::trace() still takes (const api::Beamline&, const api::TraceParams&), it must take the ir
    rayx::common::Rays trace(const ir::TraceParams& traceParams) override {
        auto core = toCore<Acc>(q, devHost, devAcc, traceParams);

        auto numRaysTotal = std::accumulate(core.sourceNumRays.begin(), core.sourceNumRays.end(), 0);
        if (numRaysTotal == 0) return rayx::common::Rays{};

        auto events = rayx::common::Rays();

        for (const auto& batchIn : createBatches(core)) {
            // generate rays from sourc
            generateRays(core, batchIn, numRaysTotal);

            // trace rays through elements
            traceBatch(core, batchIn);

            // make events dense
            auto numEventsBatch = compactEvents(core, batchIn);

            // collect events
            collectEvents(core, events, numEventsBatch);
        }

        return events;
    }

  private:
    template <typename T>
    using OptBuf = std::optional<alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>>;

    struct RaysBuf {
#define X(snake, upper_snake, camel, pascal, type) OptBuf<type> camel;
        RAYX_RAY_ATTRS(X)
#undef X
    };

    // the element type is not deducible through OptBuf, because alpaka::Buf is an alias template itself
    template <typename Buf>
    void allocOptBuf(Queue& q, std::optional<Buf>& buf, const int size) {
        using Elem = alpaka::Elem<Buf>;
        using Idx  = alpaka::Idx<Buf>;

        const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
        if (shouldAlloc) buf = alpaka::allocAsyncBufIfSupported<Elem, Idx>(q, nextPowerOfTwo(size));
    }

    void allocRaysBuf(Queue& q, RaysBuf& rays, const int size, common::RayAttrMask attrRecordMask){
#define X(snake, upper_snake, camel, pascal, type) \
    if (!!(attrRecordMask & common::RayAttrMask::pascal)) allocOptBuf(q, rays.camel, size);
        RAYX_RAY_ATTRS(X)
#undef X
    }

    RaysView createView(RaysBuf& raysBuf) {
        RaysView view;
#define X(snake, upper_snake, camel, pascal, type) view.camel = raysBuf.camel ? alpaka::getPtrNative(*raysBuf.camel) : nullptr;
        RAYX_RAY_ATTRS(X)
#undef X
        return view;
    }

    struct BatchIn {
        int startIndexSource;
        int startIndexGlobal;
        int numRays;
        int sourceObjectId;
        const core::Source* source;  // points into core.sources, which resides on the device
    };

    DevHost devHost;
    DevAcc devAcc;
    Queue q;
    RaysBuf d_raysBatch;
    RaysBuf d_eventsBatch;
    RaysBuf d_eventsBatchCompact;
    OptBuf<bool> d_eventStoreFlags;
    OptBuf<int> d_eventStoreFlagsPrefixSum;

    std::vector<BatchIn> createBatches(const core::TraceParams<Acc>& core) {
        std::vector<BatchIn> batches;
        auto startIndexGlobal = 0;

        for (int sourceIndex = 0; sourceIndex < core.numSources; ++sourceIndex) {
            const auto* source          = alpaka::getPtrNative(core.sources) + sourceIndex;
            const auto numRaysSource    = core.sourceNumRays[sourceIndex];
            const auto numBatchesSource = (numRaysSource + core.maxBatchSize - 1) / core.maxBatchSize;

            for (int batchIndex = 0; batchIndex < numBatchesSource; ++batchIndex) {
                const auto startIndexSource = batchIndex * core.maxBatchSize;
                const auto numRaysBatch     = std::min(core.maxBatchSize, numRaysSource - startIndexSource);

                batches.push_back(BatchIn{
                    .startIndexSource = startIndexSource,
                    .startIndexGlobal = startIndexGlobal,
                    .numRays          = numRaysBatch,
                    .eventsCapacity   = numRaysBatch * core.maxEvents,
                    .sourceObjectId   = core.sourceObjectIds[sourceIndex],
                    .source           = source,
                });

                startIndexGlobal += numRaysBatch;
            }
        }

        return batches;
    }

    void generateRays(const core::TraceParams<Acc>& core, const BatchIn& batchIn, const int numRaysTotal) {
        allocRaysBuf(q, d_raysBatch, batchIn.numRays, common::RayAttrMask::All);
        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, GenerateRaysKernel{}, createView(d_raysBatch), batchIn.startIndexSource,
                                  batchIn.startIndexGlobal, numRaysTotal, core.seed, batchIn.sourceObjectId, batchIn.source, batchIn.numRays);
    }

    void traceBatch(const core::TraceParams<Acc>& core, const BatchIn& batchIn) {
        allocRaysBuf(q, d_eventsBatch, batchIn.eventsCapacity, core.attrRecordMask);
        allocOptBuf(q, d_eventStoreFlags, batchIn.eventsCapacity);
        alpaka::memset(q, *d_eventStoreFlags, 0, batchIn.eventsCapacity);

        if (core.sequential) traceBatchSequential(core, batchIn);
        return traceBatchNonSequential(core, batchIn);
    }

    void traceBatchSequential(const core::TraceParams<Acc>& core, const BatchIn& batchIn) {
        const auto constState = TraceKernelConstState{
            .maxEvents                = core.maxEvents,
            .rays                     = alpaka::getPtrNative(*d_raysBatch),
            .objectTransforms         = alpaka::getPtrNative(core.transforms),
            .surfaceElementGeometries = alpaka::getPtrNative(core.surfaceElementGeometries),
            .surfaceElementBehaviors  = alpaka::getPtrNative(core.surfaceElementBehaviors),
            .surfaceElementObjectIds  = alpaka::getPtrNative(core.surfaceElementObjectIds),
            .numSurfaceElements       = core.numSurfaceElements,
            .source                   = batchIn.source,
            .materials                = core.materials,  // core::MaterialTable holds device pointers already
            .objectRecordMask         = alpaka::getPtrNative(core.objectRecordMask),
            .attrRecordMask           = core.attrRecordMask,
        };

        auto mutableState = TraceKernelMutableState{
            .events          = createView(d_eventsBatch),
            .eventStoreFlags = alpaka::getPtrNative(*d_eventStoreFlags),
        };

        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, TraceSequentialKernel{}, constState, mutableState, batchIn.numRays);
    }

    void traceBatchNonSequential(const core::TraceParams<Acc>& core, const BatchIn& batchIn) {
        // TODO: implement
        throw std::runtime_error("non-sequential tracing is not yet implemented");
    }

    int compactEvents(const core::TraceParams<Acc>& core, const BatchIn& batchIn) {
        // TODO: temporary buffers can be cached to avoid reallocation
        auto h_eventStoreFlags          = std::make_unique<bool[]>(batchIn.eventsCapacity);
        auto h_eventStoreFlagsPrefixSum = std::vector<int>(batchIn.eventsCapacity);
        alpaka::memcpy(q, alpaka::createView(devHost, h_eventStoreFlags.get(), batchIn.eventsCapacity), *d_eventStoreFlags, batchIn.eventsCapacity);
        std::exclusive_scan(h_eventStoreFlags.get(), h_eventStoreFlags.get() + batchIn.eventsCapacity, h_eventStoreFlagsPrefixSum.begin(), 0);
        // the exclusive scan does not account for the last flag, so it is added here to get the total count
        const auto numEventsBatch = h_eventStoreFlagsPrefixSum[batchIn.eventsCapacity - 1] + (h_eventStoreFlags[batchIn.eventsCapacity - 1] ? 1 : 0);
        allocOptBuf(q, d_eventStoreFlagsPrefixSum, batchIn.eventsCapacity);
        alpaka::memcpy(q, *d_eventStoreFlagsPrefixSum, alpaka::createView(devHost, h_eventStoreFlagsPrefixSum, batchIn.eventsCapacity),
                       batchIn.eventsCapacity);
        allocRaysBuf(q, d_eventsBatchCompact, batchIn.eventsCapacity, core.attrRecordMask);

        auto execKernel = [&]<typename TOptBuf>(TOptBuf& compactAttrBuf, const TOptBuf& attrBuf) {
            execWithValidWorkDiv<Acc>(devAcc, q, batchIn.eventsCapacity, ScatterCompactKernel{}, alpaka::getPtrNative(*compactAttrBuf),
                                      alpaka::getPtrNative(*attrBuf), alpaka::getPtrNative(*d_eventStoreFlagsPrefixSum),
                                      alpaka::getPtrNative(*d_eventStoreFlags), batchIn.eventsCapacity);
        };

#define X(snake, upper_snake, camel, pascal, type) \
    if (!!(core.attrRecordMask & common::RayAttrMask::pascal)) execKernel(d_eventsBatchCompact.camel, d_eventsBatch.camel);
        RAYX_RAY_ATTRS(X)
#undef X

        return numEventsBatch;
    }

    void collectEvents(const core::TraceParams<Acc>& core, rayx::common::Rays& events, const int numEventsBatch) {
#define X(snake, upper_snake, camel, pascal, type)                                                                                             \
    if (!!(core.attrRecordMask & common::RayAttrMask::pascal)) {                                                                               \
        events.camel.reserve(events.camel.size() + numEventsBatch);                                                                            \
        alpaka::memcpy(q, alpaka::createView(devHost, events.camel.data() + events.camel.size(), numEventsBatch), *d_eventsBatchCompact.camel, \
                       numEventsBatch);                                                                                                        \
    }
        RAYX_RAY_ATTRS(X)
#undef X
    }
};

}  // namespace rayx::detail
