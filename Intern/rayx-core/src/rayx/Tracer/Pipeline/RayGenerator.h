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

#include "rayx/Io/Error.h"
#include "rayx/Tracer/Kernel/Rand.h"
#include "rayx/Tracer/Kernel/RecordEvent.h"
#include "rayx/Tracer/Pipeline/Batch.h"
#include "rayx/Tracer/Pipeline/Device.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail {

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

}  // namespace rayx::detail
