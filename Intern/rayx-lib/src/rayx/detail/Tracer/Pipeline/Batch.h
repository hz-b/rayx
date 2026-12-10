/**
 *  @file
 *  @brief How a trace is cut into batches, and what the stages of the pipeline hand to each other for one batch.
 */

#pragma once

#include <algorithm>
#include <alpaka/alpaka.hpp>
#include <vector>

#include "rayx/detail/Tracer/Kernel/RaysView.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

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

}  // namespace rayx::detail
