#pragma once

namespace rayx::detail {

/// manages ray generation from sources and tracing those rays through elements
template <typename AccTag>
class TracerImpl : public ITracerImpl {
public:
    using Acc = alpaka::TagToAcc<AccTag, alpaka::DimInt<1>, int32_t>;
    using DevHost = alpaka::DevCpu;
    using DevAcc = alpaka::Dev<Acc>;
    using Queue = alpaka::Queue<Acc, alpaka::Blocking>; // TODO: make non-blocking

    rayx::common::Rays trace(const rayx::api::Beamline& beamline, const rayx::api::TraceParams& traceParams) override;

private:
};

template <typename AccTag>
rayx::common::Rays TracerImpl::trace(const rayx::api::Beamline& beamline, const rayx::api::TraceParams& traceParams) {
    const auto platformHost = alpaka::PlatformCpu{};
    const auto devHost      = alpaka::getDevByIdx(platformHost, 0);
    const auto platformAcc  = alpaka::Platform<Acc>{};
    const auto devAcc       = alpaka::getDevByIdx(platformAcc, 0);
    using Queue             = alpaka::Queue<Acc, alpaka::Blocking>; // TODO: make non-blocking
    auto q                  = Queue(devAcc);

    auto core = toCore<Acc>(q, devHost, devAcc, traceParams);

    for (const auto& batch : createBatches(q, devHost, devAcc, core)) {
        traceBatch(q, devHost, devAcc, core, batch);
    }

    auto mutableState = SequentialElements::MutableState{
        // buffers
        .outputEvents = // TODO
    };

    return trace(ir);
}

template <typename AccTag>
rayx::common::Rays TracerImpl::traceBatch(Queue q, DevHost devHost, DevAcc devAcc, const core::TraceParams<Acc>& core, const Batch& batch) {
    const auto constState = SequentialElements::ConstState{
        .objectTransforms        = alpaka::getPtrNative(core.transforms),
        .surfaceElements         = alpaka::getPtrNative(core.surfaceElementGeometries),
        .surfaceElementObjectIds = alpaka::getPtrNative(core.surfaceElementObjectIds),
        .numElements             = core.numElements,
        .sources                 = alpaka::getPtrNative(core.sources),
        .materialIndices         = alpaka::getPtrNative(core.materials.offsets),
        .materialTable           = alpaka::getPtrNative(core.materials.energies),
        .objectRecordMask        = alpaka::getPtrNative(core.objectRecordMask),
        .attrRecordMask          = core.attrRecordMask,
    };
}

struct Batch {
    int startRayIndex;
    int numRaysBatch;
    Source* source;
};

template <typename AccTag>
std::vector<Batch> TracerImpl::createBatches(Queue q, DevHost devHost, DevAcc devAcc, const core::TraceParams<Acc>& core) {
    std::vector<Batch> batches;

    for (int sourceIndex = 0; sourceIndex < core.numSources; ++sourceIndex) {
        const auto source = core.sources[sourceIndex];
        const auto numRaysSource = source.numRaysTotal;
        const auto numBatchesSource = (numRaysSource + core.maxBatchSize - 1) / core.maxBatchSize;

        for (int batchIndex = 0; batchIndex < numBatchesSource; ++batchIndex) {
            const auto startRayIndex = batchIndex * core.maxBatchSize;
            const auto numRaysBatch = std::min(core.maxBatchSize, numRaysSource - startRayIndex);

            batches.push_back(Batch{
                .startRayIndex = startRayIndex,
                .numRaysBatch = numRaysBatch,
                .source = &source,
            });
        }
    }

    return batches;
