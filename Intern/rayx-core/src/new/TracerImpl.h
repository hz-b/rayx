#pragma once

namespace rayx::detail {

namespace {

struct RaysView {
#define X(snake, upper_snake, camel, pascal, type) type* camel;
RAYX_RAY_ATTRS
#undef X
};

struct GenerateRaysKernel {
    template <typename Acc, typename Source>
    RAYX_FN_ACC void operator()(
        const Acc& __restrict acc,
        RaysView dstRays,
        const int startIndexSource,
        const int startIndexGlobal,
        const int sourceId,
        const Source* source,
        const int n
    ) const {
        const auto gid = alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0];

        if (gid < n) {
            const auto rayPathIndex = startRayIndex + gid;
            auto rand               = Rand(rayPathIndex, numRaysTotal, seed);
            const auto ray          = source.genRay(rayPathIndex, sourceId, energyDistribution, rand);
            const auto dstIndex     = startRayIndexBatch + gid;
            storeRay(dstIndex, dstRays, ray);
        }
    }
};

struct TraceSequentialKernel {
    template <typename Acc, typename Source>
    RAYX_FN_ACC void operator()(
        const Acc& __restrict acc,
        const ConstState& __restrict constState,
        MutableState& __restrict mutableState,
        const int n
    ) const {
        const auto gid = alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0];
        if (gid < n) traceSequential(gid, constState, mutableState);
    }
};

}

/// manages ray generation from sources and tracing those rays through elements
template <typename AccTag>
class TracerImpl : public ITracerImpl {
public:
    using Acc = alpaka::TagToAcc<AccTag, alpaka::DimInt<1>, int32_t>;
    using DevHost = alpaka::DevCpu;
    using DevAcc = alpaka::Dev<Acc>;
    using Queue = alpaka::Queue<Acc, alpaka::Blocking>; // TODO: make non-blocking

    TracerImpl(int deviceIndex) : m_devHost(alpaka::getDevByIdx(alpaka::PlatformCpu{}, 0)), m_devAcc(alpaka::getDevByIdx(alpaka::Platform<Acc>{}, deviceIndex)), q(devAcc) {}

    rayx::common::Rays trace(const ir::TraceParams& traceParams) override;

private:
    template <typename T>
    using OptBuf = std::optional<alpaka::Buf<Acc, bool, alpaka::DimInt<1>, int32_t>>;

    struct RaysBuf {
#define X(snake, upper_snake, camel, pascal, type) OptBuf<type> camel;
    RAYX_RAY_ATTRS
#undef X
    };

    int nextPowerOfTwo(const int value) { return static_cast<int>(glm::pow(2, glm::ceil(glm::log(value) / glm::log(2)))); }

    template <typename T>
    void allocOptBuf(Queue& q, std::optional<alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>& buf, const int size) {
        const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
        if (shouldAlloc) RAYX_VERB << (!buf ? "new alloc on device: " : "realloc on device: ") << nextPowerOfTwo(size * sizeof(T)) << " bytes";
        if (shouldAlloc) buf = alpaka::allocAsyncBufIfSupported<T, int32_t>(q, nextPowerOfTwo(size));
    }

    void allocRaysBuf(Queue& q, RaysBuf<Acc>& rays, const int size, common::RayAttrMask attrRecordMask) {
#define X(snake, upper_snake, camel, pascal, type) if (!!(attrRecordMask & common::RayAttrMask::pascal)) allocOptBuf(q, rays.camel, size);
       RAYX_RAY_ATTRS
#undef X
        return d_rays;
    }

    RaysView createView(RaysBuf& raysBuf) {
        RaysView view;
#define X(snake, upper_snake, camel, pascal, type) view.camel = raysBuf.camel ? alpaka::getPtrNative(*raysBuf.camel) : nullptr;
        RAYX_RAY_ATTRS
#undef X
        return view;
    }

    struct BatchIn {
        int startIndexSource;
        int startIndexGlobal;
        int numRays;
        int sourceId;
        Source* source;
    };

    struct BatchOut {
        RaysView events;
        bool* eventStoreFlags;
    };



    DevHost devHost;
    DevAcc devAcc;
    Queue q;
    RaysBuf d_eventsBatch;
    RaysBuf d_eventsBatchCompact;
    OptBuf<bool> d_eventStoreFlags;
    OptBuf<int> d_eventStoreFlagsPrefixSum;



    rayx::common::Rays trace(const ir::TraceParams& traceParams) {
        auto core = toCore<Acc>(q, devHost, devAcc, traceParams);

        auto numRaysTotal = std::accumulate(core.sourceNumRays.begin(), core.sourceNumRays.end(), 0);
        if (numRaysTotal == 0) {
            RAYX_VERB << "no rays to trace";
            return rayx::common::Rays{};
        }

        auto numEventsTotal = 0;
        auto eventsBatch = rayx::common::Rays();

        for (const auto& batchIn : createBatches(core)) {
            const auto eventsBatchCapacity = batchIn.numRays * core.maxEvents;

            // generate rays from source
            // generated rays are stored in batchOut
            auto batchOut = generateRays(core, batchIn, batchOut);

            // trace rays through elements
            traceBatch(qcore, batchIn, batchOut); 

            // make events dense
            auto numEventsBatch = compactEvents(batchOut);
            numEventsTotal += numEventsBatch;

            // collect events
            collectEvents(eventsBatch, numEventsBatch);
        }

        return eventsBatch;
    }

    std::vector<Batch> createBatches(const core::TraceParams<Acc>& core) {
        std::vector<Batch> batches;
        auto startIndexGlobal = 0;

        for (int sourceIndex = 0; sourceIndex < core.numSources; ++sourceIndex) {
            const auto* source = alpaka::getPtrNative(core.sources) + sourceIndex;
            const auto numRaysSource = core.sourceNumRays[sourceIndex];
            const auto numBatchesSource = (numRaysSource + core.maxBatchSize - 1) / core.maxBatchSize;

            for (int batchIndex = 0; batchIndex < numBatchesSource; ++batchIndex) {
                const auto startIndexSource = batchIndex * core.maxBatchSize;
                const auto numRaysBatch = std::min(core.maxBatchSize, numRaysSource - startIndexSource);

                batches.push_back(Batch{
                    .startIndexSource = startIndexSource,
                    .startIndexGlobal = startIndexGlobal,
                    .numRays          = numRaysBatch,
                    .sourceId         = sourceIndex,
                    .source = source,
                });

                globalStartIndex += numRaysBatch;
            }
        }

        return batches;
    }

    BatchOut generateRays(const core::TraceParams<Acc>& core, const BatchIn& batchIn) {
        // TODO: stored flag should be set per ray, only of record object id is set for the source
        allocRaysBuf(q, d_eventsBatch, eventsBatchCapacity, core.attrRecordMask);
        allocOptBuf(q, d_eventStoreFlags, eventsBatchCapacity);
        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, BlockSizeConstraint::None{}, GenerateRaysKernel{},
                                  alpaka::getPtrNative(d_eventsBatch), batchIn.startIndexSource, batchIn.startIndexGlobal, batchIn.sourceId, batchIn.source, batchIn.numRays);
        return BatchOut{
            .events          = createView(d_eventsBatch),
            .eventStoreFlags = alpaka::getPtrNative(*d_eventStoreFlags),
        };
    }

    void traceBatch(const core::TraceParams<Acc>& core, const BatchIn& batchIn, BatchOut& batchOut) {
        if (core.sequential)
            return traceBatchSequential(q, devAcc, core, batchIn, batchOut);
        return traceBatchNonSequential(q, devAcc, core, batchIn, batchOut);
    }

    void traceBatchSequential(const core::TraceParams<Acc>& core, const BatchIn& batchIn, BatchOut& batchOut) {
        const auto constState = SequentialElements::ConstState{
            .seed                    = core.seed,
            .startIndexGlobal        = batchIn.startIndexGlobal,
            .numRaysBatch            = batchIn.numRays,
            .objectTransforms        = alpaka::getPtrNative(core.transforms),
            .surfaceElements         = alpaka::getPtrNative(core.surfaceElementGeometries),
            .surfaceElementObjectIds = alpaka::getPtrNative(core.surfaceElementObjectIds),
            .numElements             = core.numElements,
            .source                  = batchIn.source,
            .materialIndices         = alpaka::getPtrNative(core.materials.offsets),
            .materialTable           = alpaka::getPtrNative(core.materials.energies),
            .objectRecordMask        = alpaka::getPtrNative(core.objectRecordMask),
            .attrRecordMask          = core.attrRecordMask,
        };

        auto mutableState = SequentialElements::MutableState{
            .events = raysBufToRaysPtr(batchOut.events),
            .eventStoreFlags = alpaka::getPtrNative(*batchOut.eventStoreFlags),
        };

        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, BlockSizeConstraint::None{}, TraceSequentialKernel{}, constState, mutableState, batchIn.numRays);
    }

    void traceBatchNonSequential(const core::TraceParams<Acc>& core, const BatchInput& batchIn, BatchOutput& batchOut) {
        // TODO: implement
    }

    int compactEvents() {
        auto h_eventStoreFlags = std::make_unique<bool[]>(eventsBatchCapacity);
        auto h_eventStoreFlagsPrefixSum = std::vector<int>(eventsBatchCapacity);
        alpaka::memcpy(q, alpaka::createView(devHost, h_eventStoreFlags.get(), eventsBatchCapacity), *d_eventStoreFlags, eventsBatchCapacity);
        const auto h_eventStoreFlagsPrefixSumEnd = std::exclusive_scan(
            h_eventStoreFlags.get(), h_eventStoreFlags.get() + eventsBatchCapacity, h_eventStoreFlagsPrefixSum.begin(), 0);
        const auto numEventsBatch =
            *(h_eventStoreFlagsPrefixSumEnd - 1);  // access the last element of the exclusive scan result to get the total count
        alpaka::memcpy(q, *d_eventStoreFlagsPrefixSum,
                       alpaka::createView(devHost, h_eventStoreFlagsPrefixSum, eventsBatchCapacity), eventsBatchCapacity);
        allocRaysBuf(q, d_eventsBatchCompact, eventsBatchCapacity, core.attrRecordMask);

        auto execKernel = [&]<typename TOptBuf>(TOptBuf& compactAttrBuf, const TOptBuf& attrBuf) {
            execWithValidWorkDiv<Acc>(devAcc, q, numEventsBatchAccountForGridStride, BlockSizeConstraint::None{}, ScatterCompactKernel{},
                                      alpaka::getPtrNative(*compactAttrBuf), alpaka::getPtrNative(*attrBuf),
                                      alpaka::getPtrNative(*m_resources.d_eventStoreFlagsPrefixSum),
                                      alpaka::getPtrNative(*m_resources.d_eventStoreFlags), numEventsBatchAccountForGridStride);
        };

#define X(snake, upper_snake, camel, pascal, type) \
    if (!!(attrRecordMask & RayAttrMask::flag)) execKernel(m_resources.d_compactEventsBatch.name, m_resources.d_eventsBatch.name);
        RAYX_X_MACRO_RAY_ATTR
#undef X

        return numEventsBatch;
    }

    void collectEvents(rayx::common::Rays& eventsBatch, const int numEventsBatch) {
        auto h_eventsBatchCompact = rayx::common::Rays();
#define X(snake, upper_snake, camel, pascal, type) \
    if (!!(attrRecordMask & RayAttrMask::flag)) { \
        h_eventsBatchCompact.camel.resize(numEventsBatch); \
        alpaka::memcpy(q, alpaka::createView(devHost, h_eventsBatchCompact.camel.data(), numEventsBatch), *d_eventsBatchCompact.camel, numEventsBatch); \
        eventsBatch.camel.insert(eventsBatch.camel.end(), h_eventsBatchCompact.camel.begin(), h_eventsBatchCompact.camel.end()); \
    }
        RAYX_X_MACRO_RAY_ATTR
#undef X
    }
};

}  // namespace rayx::detail
};
