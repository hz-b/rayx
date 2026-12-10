/**
 *  @file
 *  @brief Lowering the intermediate representation to the device model.
 *
 *  what goes here:
 *  - reorganize the model to suit tracing
 *  - upload the model to the device
 */

#pragma once

#include <algorithm>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <variant>
#include <vector>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Model/model_ir.h"
#include "rayx/detail/Tracer/Kernel/Sources/DipoleSource.h"
#include "rayx/detail/Tracer/Kernel/Sources/SimpleUndulatorSource.h"
#include "rayx/detail/Tracer/Tracer.h"
#include "rayx/detail/Tracer/model_core.h"

namespace rayx::detail {

/**
 *  everything the conversion needs while it walks the ir:
 *  - the host side of the core model, one buffer per field of model_core::TraceParams. filled by the collect() overloads.
 *  - the device buffers that the core model points into. they are handed over to the returned model_core::TraceParams.
 *
 *  all copies to the device are async, so every host buffer they read from lives here and dies only after alpaka::wait(q).
 */
template <typename Queue, typename Acc>
struct Context {
    Queue q;
    alpaka::DevCpu devHost;
    alpaka::Dev<Acc> devAcc;

    // objects
    std::vector<model_core::Transform> h_transforms{};  // one per object
    std::unique_ptr<bool[]> h_objectRecordMask{};       // std::vector<bool> is a bitset, the copy needs real bools

    // elements
    std::vector<model_core::SurfaceElementGeometry> h_surfaceElementGeometries{};
    std::vector<model_core::Behavior> h_surfaceElementBehaviors{};
    std::vector<int> h_surfaceElementObjectIds{};

    // sources
    std::vector<model_core::Source> h_sources{};
    std::vector<int> h_sourceNumRays{};
    std::vector<int> h_sourceObjectIds{};

    // materials, all entries of the baked material set concatenated
    std::vector<int32_t> h_materialOffsets{};
    std::vector<double> h_materialEnergies{};
    std::vector<rayx::detail::complex::Complex> h_materialRefractiveIndices{};

    // the prefix weights of the WeightedValuesDistributions. they are computed here, so they need storage of their own.
    // moving the inner vectors (when the outer one grows) keeps their data pointers valid.
    std::vector<std::vector<double>> h_prefixWeights{};

    // device buffers that are referenced by pointer from within the core model, instead of being a field of model_core::TraceParams
    std::vector<model_core::Buf<Acc, model_core::CoatingLayer>> d_coatings{};  // one per coating
    std::vector<model_core::Buf<Acc, double>> d_distributionPrefixWeights{};   // one per WeightedValuesDistribution
    std::vector<model_core::Buf<Acc, double>> d_distributionWeights{};         // one per smooth WeightedValuesDistribution
    std::vector<model_core::Buf<Acc, double>> d_distributionValues{};          // one per ValuesDistribution and WeightedValuesDistribution

    /**
     *  the async copies read from the host buffers above, so the queue must be done with them before they die.
     *  this also covers the paths that leave the conversion by throwing.
     */
    ~Context() { alpaka::wait(q); }

    /// numObjects is an upper bound for the elements and the sources. the exact counts would need another pass.
    void reserve(size_t numObjects) {
        h_transforms.reserve(numObjects);
        h_surfaceElementGeometries.reserve(numObjects);
        h_surfaceElementBehaviors.reserve(numObjects);
        h_surfaceElementObjectIds.reserve(numObjects);
        h_sources.reserve(numObjects);
        h_sourceNumRays.reserve(numObjects);
        h_sourceObjectIds.reserve(numObjects);
    }
};

/// allocates a device buffer and starts copying the host data into it. the host data must outlive the copy, see ~Context()
template <typename Ctx, typename T>
inline auto upload(Ctx& ctx, const T* hostData, size_t size) {
    const auto extent = static_cast<int32_t>(size);
    auto d_buf        = alpaka::allocAsyncBufIfSupported<T, int32_t>(ctx.q, extent);
    alpaka::memcpy(ctx.q, d_buf, alpaka::createView(ctx.devHost, hostData, extent));
    return d_buf;
}

template <typename Ctx, typename T>
inline auto upload(Ctx& ctx, const std::vector<T>& hostData) {
    return upload(ctx, hostData.data(), hostData.size());
}

// deleted function, that catches missing implementations of toCore() and prevents infinite recursion
// when compiler tries to call this function, it is probably because an implementation of toCore() is missing for a type
template <typename Ctx, typename T>
inline void toCore(Ctx&, const T&) = delete;

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

template <typename Ctx>
inline model_core::Coating toCore(Ctx& ctx, const model_ir::Coating& coating) {
    // copied straight from the ir, which stays alive until alpaka::wait(q)
    auto d_coating = upload(ctx, coating);

    // material indices need no conversion: the device material table has the same order as model_ir::BakedMaterialSet
    auto result = model_core::Coating{
        .layers    = alpaka::getPtrNative(d_coating),
        .numLayers = static_cast<int>(coating.size()),
    };
    ctx.d_coatings.push_back(std::move(d_coating));
    return result;
}

template <typename Ctx>
inline model_core::Behavior toCore(Ctx& ctx, const model_ir::MirrorBehavior& behavior) {
    return model_core::MirrorBehavior{
        .substrate = behavior.substrate,
        .coating   = toCore(ctx, behavior.coating),
    };
}

template <typename Ctx>
inline model_core::Behavior toCore(Ctx& ctx, const model_ir::FoilBehavior& behavior) {
    return model_core::FoilBehavior{
        .substrateThickness = behavior.substrateThickness,
        .coating            = toCore(ctx, behavior.coating),
        .substrate          = behavior.substrate,
    };
}

template <typename Ctx>
inline model_core::Behavior toCore(Ctx&, const model_ir::SlitBehavior& behavior) {
    return model_core::SlitBehavior{
        .slitArea     = behavior.slitArea,
        .beamstopArea = behavior.beamstopArea.value_or(model_ir::DiffractiveArea{}),
        .hasBeamstop  = behavior.beamstopArea.has_value(),
    };
}

template <typename Ctx>
inline model_core::Behavior toCore(Ctx& ctx, const model_ir::Behavior& behavior) {
    return std::visit(
        [&]<typename T>(const T& b) -> model_core::Behavior {
            if constexpr (variant_contains_v<T, model_core::Behavior>)
                return b;
            else
                return toCore(ctx, b);
        },
        behavior);
}

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

/// the values of a distribution on the device; copied straight from the ir, which stays alive until alpaka::wait(q)
template <typename Ctx>
inline double* uploadValues(Ctx& ctx, const std::vector<double>& values) {
    auto d_values      = upload(ctx, values);
    auto* const result = alpaka::getPtrNative(d_values);
    ctx.d_distributionValues.push_back(std::move(d_values));
    return result;
}

/// values without weights are equally likely, which model_core::WeightedValuesDistribution marks with no prefix weights
template <typename Ctx>
inline model_core::Distribution toCore(Ctx& ctx, const model_ir::WeightedValuesDistribution& dist) {
    const auto size = dist.values.size();
    if (!dist.weights) {
        return model_core::WeightedValuesDistribution{
            .prefixWeights = nullptr,
            .values        = uploadValues(ctx, dist.values),
            .weights       = nullptr,
            .weightSum     = 0.0,
            .size          = static_cast<int>(size),
            .smooth        = false,
        };
    }

    const auto& weights = dist.weights->values;
    const auto smooth   = dist.weights->smooth;

    // the masses to draw from: one per value, or one per segment between two neighbouring values when smooth
    // TODO: this algorithm can actually run on device
    std::vector<double> prefixWeights;
    if (!smooth) {
        prefixWeights.resize(size);
        std::inclusive_scan(weights.begin(), weights.end(), prefixWeights.begin());
    } else if (size >= 2) {
        prefixWeights.resize(size - 1);
        for (size_t i = 0; i + 1 < size; ++i) prefixWeights[i] = (weights[i] + weights[i + 1]) / 2.0 * (dist.values[i + 1] - dist.values[i]);
        std::inclusive_scan(prefixWeights.begin(), prefixWeights.end(), prefixWeights.begin());
    }

    // keep the computed data alive until the async copy has finished
    const auto& h_prefixWeights = ctx.h_prefixWeights.emplace_back(std::move(prefixWeights));
    auto d_prefixWeights        = upload(ctx, h_prefixWeights);

    auto result = model_core::WeightedValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .values        = uploadValues(ctx, dist.values),
        .weights       = nullptr,
        .weightSum     = h_prefixWeights.empty() ? 0.0 : h_prefixWeights.back(),
        .size          = static_cast<int>(size),
        .smooth        = smooth,
    };
    if (smooth) {
        // copied straight from the ir, which stays alive until alpaka::wait(q)
        auto d_weights = upload(ctx, weights);
        result.weights = alpaka::getPtrNative(d_weights);
        ctx.d_distributionWeights.push_back(std::move(d_weights));
    }
    ctx.d_distributionPrefixWeights.push_back(std::move(d_prefixWeights));
    return result;
}

template <typename Ctx>
inline model_core::Distribution toCore(Ctx& ctx, const model_ir::Distribution& dist) {
    return std::visit(
        [&]<typename T>(const T& d) -> model_core::Distribution {
            if constexpr (variant_contains_v<T, model_core::Distribution>)
                return d;
            else
                return toCore(ctx, d);
        },
        dist);
}

/// a distribution of a product source; `strides` holds the stride of each of the source's dimensions
template <typename Ctx>
inline model_core::ProductDistribution toCore(Ctx& ctx, const model_ir::ProductDistribution& dist, const std::vector<int>& strides) {
    return std::visit(overload{
                          [](double d) -> model_core::ProductDistribution { return d; },
                          [&](const model_ir::ValuesDistribution& d) -> model_core::ProductDistribution {
                              return model_core::ValuesDistribution{
                                  .values = uploadValues(ctx, d.values), .stride = strides[d.dimension], .size = static_cast<int>(d.values.size())};
                          },
                          [&](const model_ir::LinSpaceDistribution& d) -> model_core::ProductDistribution {
                              const bool single = d.numSamples == 1;
                              return model_core::LinSpaceDistribution{.from       = d.from,
                                                                      .step       = single ? 0.0 : (d.to - d.from) / (d.numSamples - 1),
                                                                      .to         = single ? d.from : d.to,
                                                                      .numSamples = d.numSamples,
                                                                      .stride     = strides[d.dimension]};
                          },
                      },
                      dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

template <typename Ctx>
inline model_core::Source toCore(Ctx& ctx, const model_ir::PointSource& source) {
    return model_core::PointSource{
        .originShiftAlongDirection = source.originShiftAlongDirection,
        .rayOrigin =
            {
                toCore(ctx, source.rayOrigin[0]),
                toCore(ctx, source.rayOrigin[1]),
                toCore(ctx, source.rayOrigin[2]),
            },
        .rayAngle =
            {
                toCore(ctx, source.rayAngle[0]),
                toCore(ctx, source.rayAngle[1]),
            },
        .rayEnergy    = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
inline model_core::Source toCore(Ctx& ctx, const model_ir::ProductSource& source) {
    // the stride of a dimension: the product of the sizes of all dimensions before it, the first varying fastest
    std::vector<int> strides(source.dimensionSizes.size());
    int stride = 1;
    for (size_t i = 0; i < strides.size(); ++i) {
        strides[i] = stride;
        stride *= source.dimensionSizes[i];
    }

    return model_core::ProductSource{
        .originShiftAlongDirection = source.originShiftAlongDirection,
        .rayOrigin =
            {
                toCore(ctx, source.rayOrigin[0], strides),
                toCore(ctx, source.rayOrigin[1], strides),
                toCore(ctx, source.rayOrigin[2], strides),
            },
        .rayAngle =
            {
                toCore(ctx, source.rayAngle[0], strides),
                toCore(ctx, source.rayAngle[1], strides),
            },
        .rayEnergy    = toCore(ctx, source.rayEnergy, strides),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
inline model_core::Source toCore(Ctx&, const model_ir::SimpleUndulatorSource& source) {
    return kernel::toCoreSimpleUndulatorSource(source);
}

template <typename Ctx>
inline model_core::Source toCore(Ctx&, const model_ir::DipoleSource& source) {
    return kernel::toCoreDipoleSource(source);
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

inline model_core::Transform toCore(const glm::dmat4& globalTransform) {
    return model_core::Transform{
        .in  = glm::inverse(globalTransform),
        .out = globalTransform,
    };
}

/// collects one object into the host buffers of its kind. one overload per kind, picked while visiting the model_ir::Object.
template <typename Ctx>
inline void collect(Ctx& ctx, int objectId, const model_ir::SurfaceElement& element) {
    ctx.h_surfaceElementGeometries.push_back(model_core::SurfaceElementGeometry{
        .area       = element.area,
        .curvature  = element.curvature,
        .slopeError = element.slopeError,
    });
    ctx.h_surfaceElementBehaviors.push_back(toCore(ctx, element.behavior));
    ctx.h_surfaceElementObjectIds.push_back(objectId);
}

template <typename Ctx, typename T>
    requires variant_contains_v<T, model_ir::Source>
inline void collect(Ctx& ctx, int objectId, const T& source) {
    ctx.h_sources.push_back(toCore(ctx, source));
    ctx.h_sourceNumRays.push_back(source.numRays);  // every ir source states its total number of rays
    ctx.h_sourceObjectIds.push_back(objectId);
}

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

/// collects the host side of model_core::MaterialTable: all entries concatenated, with an offset per material
template <typename Ctx>
inline void collect(Ctx& ctx, const model_ir::BakedMaterialSet& bakedMaterialSet) {
    ctx.h_materialOffsets.reserve(bakedMaterialSet.entries.size() + 1);
    ctx.h_materialOffsets.push_back(0);

    for (const auto& entry : bakedMaterialSet.entries) {
        ctx.h_materialEnergies.insert(ctx.h_materialEnergies.end(), entry.energies.begin(), entry.energies.end());
        ctx.h_materialRefractiveIndices.insert(ctx.h_materialRefractiveIndices.end(), entry.refractiveIndices.begin(), entry.refractiveIndices.end());
        ctx.h_materialOffsets.push_back(static_cast<int32_t>(ctx.h_materialEnergies.size()));
    }
}

//////////////////////////////////////////////////////////////
// trace params
//////////////////////////////////////////////////////////////

// TODO: the 8 + 2 * numObjects is kinda obscured here. put it at a cozy place
inline int toMaxEvents(const rayx::TraceMode& traceMode, size_t numObjects) {
    return std::visit(
        overload{
            [&](const rayx::TraceModeSequential&) { return static_cast<int>(numObjects); },
            [&](const rayx::TraceModeNonSequential& nonSeq) {
                if (nonSeq.maxEvents && *nonSeq.maxEvents < 1)
                    throw InvalidInputError() << "TraceModeNonSequential::maxEvents is " << *nonSeq.maxEvents << ", must be at least 1";
                return nonSeq.maxEvents ? *nonSeq.maxEvents : static_cast<int>(8 + 2 * numObjects);
            },
        },
        traceMode);
}

template <typename Acc, typename Queue, typename DevHost, typename DevAcc>
inline model_core::TraceParams<Acc> toCore(Queue q, DevHost devHost, DevAcc devAcc, const model_ir::Beamline& beamline,
                                           const rayx::TraceParams& traceParams) {
    constexpr int DEFAULT_MAX_BATCH_SIZE = 1 << 17;  // 131072 rays per batch. TODO: compute good batch size based on SM count and memory usage

    const auto& objects   = beamline.objects;
    const auto numObjects = objects.size();

    auto ctx = Context<Queue, Acc>{
        .q       = q,
        .devHost = devHost,
        .devAcc  = devAcc,
    };
    ctx.reserve(numObjects);

    // one pass over the objects: every object contributes a transform, everything else is up to the collect() overload of its kind
    for (size_t objectId = 0; objectId < numObjects; ++objectId)
        std::visit(
            [&](const auto& object) {
                ctx.h_transforms.push_back(toCore(object.globalTransform));
                collect(ctx, static_cast<int>(objectId), object);
            },
            objects[objectId]);

    collect(ctx, beamline.bakedMaterialSet);

    // std::vector<bool> is a bitset, so the copy needs an array of real bools to read from
    ctx.h_objectRecordMask = std::make_unique<bool[]>(traceParams.objectRecordMask.size());
    std::copy(traceParams.objectRecordMask.begin(), traceParams.objectRecordMask.end(), ctx.h_objectRecordMask.get());

    // upload. the coatings and the distributions are already on their way, they were uploaded while collecting
    auto d_transforms                = upload(ctx, ctx.h_transforms);
    auto d_objectRecordMask          = upload(ctx, ctx.h_objectRecordMask.get(), traceParams.objectRecordMask.size());
    auto d_surfaceElementGeometries  = upload(ctx, ctx.h_surfaceElementGeometries);
    auto d_surfaceElementBehaviors   = upload(ctx, ctx.h_surfaceElementBehaviors);
    auto d_surfaceElementObjectIds   = upload(ctx, ctx.h_surfaceElementObjectIds);
    auto d_sources                   = upload(ctx, ctx.h_sources);
    auto d_materialOffsets           = upload(ctx, ctx.h_materialOffsets);
    auto d_materialEnergies          = upload(ctx, ctx.h_materialEnergies);
    auto d_materialRefractiveIndices = upload(ctx, ctx.h_materialRefractiveIndices);

    // wait for all async copies to finish, before the host buffers are moved from and ctx goes away
    alpaka::wait(q);

    RAYX_VERB << "uploaded " << numObjects << " object(s) to the device: " << ctx.h_sources.size() << " source(s), "
              << ctx.h_surfaceElementGeometries.size() << " surface element(s), " << ctx.d_coatings.size() << " coating(s) and "
              << ctx.d_distributionValues.size() << " values distribution(s)";
    RAYX_VERB << "uploaded " << beamline.bakedMaterialSet.entries.size() << " material(s) with " << ctx.h_materialEnergies.size()
              << " refractive index value(s)";

    return model_core::TraceParams<Acc>{
        // meta data
        .seed           = traceParams.seed,
        .sequential     = std::visit(overload{
                                         [](const rayx::TraceModeSequential&) { return true; },
                                         [](const rayx::TraceModeNonSequential&) { return false; },
                                     },
                                     traceParams.traceMode),
        .maxEvents      = toMaxEvents(traceParams.traceMode, numObjects),
        .attrRecordMask = traceParams.attrRecordMask,
        .maxBatchSize   = traceParams.maxBatchSize.value_or(DEFAULT_MAX_BATCH_SIZE),

        // objects
        .transforms       = std::move(d_transforms),
        .objectRecordMask = std::move(d_objectRecordMask),
        .numObjects       = static_cast<int>(numObjects),

        // elements
        .surfaceElementGeometries = std::move(d_surfaceElementGeometries),
        .surfaceElementBehaviors  = std::move(d_surfaceElementBehaviors),
        .surfaceElementObjectIds  = std::move(d_surfaceElementObjectIds),
        .numSurfaceElements       = static_cast<int>(ctx.h_surfaceElementGeometries.size()),

        // sources
        .sources         = std::move(d_sources),
        .sourceObjectIds = std::move(ctx.h_sourceObjectIds),
        .sourceNumRays   = std::move(ctx.h_sourceNumRays),
        .numSources      = static_cast<int>(ctx.h_sources.size()),

        // materials
        .materials =
            model_core::MaterialTable{
                .offsets           = alpaka::getPtrNative(d_materialOffsets),
                .energies          = alpaka::getPtrNative(d_materialEnergies),
                .refractiveIndices = alpaka::getPtrNative(d_materialRefractiveIndices),
                .numMaterials      = static_cast<int>(beamline.bakedMaterialSet.entries.size()),
            },

        // additional resources for materials, coatings and distributions
        .coatings                  = std::move(ctx.d_coatings),
        .distributionPrefixWeights = std::move(ctx.d_distributionPrefixWeights),
        .distributionWeights       = std::move(ctx.d_distributionWeights),
        .distributionValues        = std::move(ctx.d_distributionValues),
        .materialOffsets           = std::move(d_materialOffsets),
        .materialEnergies          = std::move(d_materialEnergies),
        .materialRefractiveIndices = std::move(d_materialRefractiveIndices),
    };
}

}  // namespace rayx::detail
