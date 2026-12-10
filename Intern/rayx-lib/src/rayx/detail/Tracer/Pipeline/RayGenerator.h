/**
 *  @file
 *  @brief Stage 1 of the pipeline: generating the rays of one batch from its source.
 *
 *  Like every stage, it owns the buffers it fills, so they are reused across batches and across invocations of
 *  trace(), and no other stage can reach them. What leaves the stage is a view of its buffers, which stays valid until
 *  the stage runs again.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <utility>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Tracer/Kernel/RecordEvent.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"
#include "rayx/detail/Tracer/Kernel/Sources/Source.h"
#include "rayx/detail/Tracer/Pipeline/Batch.h"
#include "rayx/detail/Tracer/Pipeline/Device.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

struct GenerateRaysKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& __restrict acc, RaysView dstRays, const int startIndexSource, const int startIndexGlobal,
                                  const int numRaysTotal, const uint64_t seedOffset, const int sourceObjectId,
                                  const model_core::Source* __restrict source, const int n) const {
        const auto gid = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);

        if (gid < n) {
            // the ray path index is unique across all sources and batches, so the rng does not depend on the batch size
            const auto rayPathIndex = startIndexGlobal + gid;
            // the index within the source, which picks the combination of a ProductSource
            const auto sourceRayIndex = startIndexSource + gid;
            auto rng                  = Rng(rayPathIndex, numRaysTotal, seedOffset);
            const auto ray            = kernel::genRay(rayPathIndex, sourceRayIndex, sourceObjectId, *source, rng);
            kernel::storeRay(gid, dstRays, ray);
        }
    }
};

/// generates the rays of one batch from its source
template <typename Acc>
class RayGenerator {
  public:
    RayGenerator(TraceQueue<Acc> q, alpaka::Dev<Acc> devAcc) : q(std::move(q)), devAcc(std::move(devAcc)) {}

    RaysView generate(const model_core::TraceParams<Acc>& core, const BatchIn& batchIn, const int numRaysTotal) {
        allocRaysBuf(q, d_rays, batchIn.numRays, RayAttrMask::All);
        const auto rays = createView(d_rays);

        const auto seedOffset = Rng(core.seed).nextUInt64();

        execWithValidWorkDiv<Acc>(devAcc, q, batchIn.numRays, GenerateRaysKernel{}, rays, batchIn.startIndexSource, batchIn.startIndexGlobal,
                                  numRaysTotal, seedOffset, batchIn.sourceObjectId, batchIn.source, batchIn.numRays);

        return rays;
    }

  private:
    TraceQueue<Acc> q;
    alpaka::Dev<Acc> devAcc;

    RaysBuf<Acc> d_rays;
};

}  // namespace rayx::detail
