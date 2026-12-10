/**
 *  @file
 *  @brief The tracer for one backend: runs the pipeline in Tracer/Pipeline batch by batch and collects the events.
 *
 *  Per batch: RayGenerator -> BatchTracer -> EventCompactor -> collectEvents. The stages share the queue and nothing
 *  else; what one hands to the next is defined in Pipeline/Batch.h.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <numeric>

#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Tracer/ITracerImpl.h"
#include "rayx/detail/Tracer/Pipeline/Batch.h"
#include "rayx/detail/Tracer/Pipeline/BatchTracer.h"
#include "rayx/detail/Tracer/Pipeline/Device.h"
#include "rayx/detail/Tracer/Pipeline/EventCompactor.h"
#include "rayx/detail/Tracer/Pipeline/RayGenerator.h"
#include "rayx/detail/Tracer/model_ir_to_core.h"

namespace rayx::detail {

/// orchestrates the stages to trace a beamline and collect the events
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
    if (containsAnyOf(core.attrRecordMask, RayAttrMask::pascal)) {                                    \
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
