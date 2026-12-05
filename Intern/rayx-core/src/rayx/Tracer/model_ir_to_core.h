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

#include "rayx/Io/Error.h"
#include "rayx/Io/Logging.h"
#include "rayx/Tracer/model_core.h"
#include "rayx/Model/model_ir.h"
#include "rayx/Tracer/Tracer.h"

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
    std::vector<model_core::Transform> h_transforms;  // one per object
    std::unique_ptr<bool[]> h_objectRecordMask;       // std::vector<bool> is a bitset, the copy needs real bools

    // elements
    std::vector<model_core::SurfaceElementGeometry> h_surfaceElementGeometries;
    std::vector<model_core::Behavior> h_surfaceElementBehaviors;
    std::vector<int> h_surfaceElementObjectIds;

    // sources
    std::vector<model_core::Source> h_sources;
    std::vector<int> h_sourceNumRays;
    std::vector<int> h_sourceObjectIds;

    // materials, all entries of the baked material set concatenated
    std::vector<int32_t> h_materialOffsets;
    std::vector<double> h_materialEnergies;
    std::vector<std::complex<double>> h_materialRefractiveIndices;

    // the prefix weights of the WeightedValuesDistributions. they are computed here, so they need storage of their own.
    // moving the inner vectors (when the outer one grows) keeps their data pointers valid.
    std::vector<std::vector<double>> h_prefixWeights;

    // device buffers that are referenced by pointer from within the core model, instead of being a field of model_core::TraceParams
    std::vector<model_core::Buf<Acc, model_core::CoatingLayer>> d_coatings;  // one per coating
    std::vector<model_core::Buf<Acc, double>> d_distributionPrefixWeights;   // one per WeightedValuesDistribution
    std::vector<model_core::Buf<Acc, double>> d_distributionValues;          // one per ValuesDistribution and WeightedValuesDistribution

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
        .substrateRoughness = behavior.substrateRoughness,
        .coating            = toCore(ctx, behavior.coating),
        .substrate          = behavior.substrate,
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

template <typename R, typename Ctx>
inline R toCore(Ctx& ctx, const model_ir::ValuesDistribution& dist) {
    // copied straight from the ir, which stays alive until alpaka::wait(q)
    auto d_values = upload(ctx, dist.values);

    auto result = model_core::ValuesDistribution{
        .values = alpaka::getPtrNative(d_values),
        .size   = static_cast<int>(dist.values.size()),
    };
    ctx.d_distributionValues.push_back(std::move(d_values));
    return result;
}

template <typename R, typename Ctx>
inline R toCore(Ctx& ctx, const model_ir::WeightedValuesDistribution& dist) {
    const auto size = dist.values.size();

    if (dist.weights.size() != size)
        throw InvalidInputError() << "WeightedValuesDistribution: " << dist.weights.size() << " weights for " << size
                                  << " values, they must have the same size";

    // TODO: this algorithm can actually run on device
    std::vector<double> prefixWeights(size);
    std::inclusive_scan(dist.weights.begin(), dist.weights.end(), prefixWeights.begin());

    // keep the computed data alive until the async copy has finished
    const auto& h_prefixWeights = ctx.h_prefixWeights.emplace_back(std::move(prefixWeights));

    // the values are copied straight from the ir, which stays alive until alpaka::wait(q)
    auto d_prefixWeights = upload(ctx, h_prefixWeights);
    auto d_values        = upload(ctx, dist.values);

    auto result = model_core::WeightedValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .values        = alpaka::getPtrNative(d_values),
        .weightSum     = size > 0 ? h_prefixWeights.back() : 0.0,
        .size          = static_cast<int>(size),
    };
    ctx.d_distributionPrefixWeights.push_back(std::move(d_prefixWeights));
    ctx.d_distributionValues.push_back(std::move(d_values));
    return result;
}

template <typename Ctx>
inline model_core::Distribution toCore(Ctx& ctx, const model_ir::Distribution& dist) {
    return std::visit(
        [&]<typename T>(const T& d) -> model_core::Distribution {
            if constexpr (variant_contains_v<T, model_core::Distribution>)
                return d;
            else
                return toCore<model_core::Distribution>(ctx, d);
        },
        dist);
}

template <typename Ctx>
inline model_core::ProductDistribution toCore(Ctx& ctx, const model_ir::ProductDistribution& dist) {
    return std::visit(
        [&]<typename T>(const T& d) -> model_core::ProductDistribution {
            if constexpr (variant_contains_v<T, model_core::ProductDistribution>)
                return d;
            else
                return toCore<model_core::ProductDistribution>(ctx, d);
        },
        dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

template <typename Ctx>
inline model_core::Source toCore(Ctx& ctx, const model_ir::PointSource& source) {
    return model_core::PointSource{
        .rayOffset = source.rayOffset,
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
        .photonEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
inline model_core::Source toCore(Ctx& ctx, const model_ir::ProductSource& source) {
    const auto numValues = [](const model_ir::ProductDistribution& dist) -> int {
        if (const auto* d = std::get_if<model_ir::ValuesDistribution>(&dist)) return static_cast<int>(d->values.size());
        return 1;  // a fixed value
    };

    return model_core::ProductSource{
        .rayOffset = source.rayOffset,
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
        .photonEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
        .dims =
            {
                numValues(source.rayOrigin[0]),
                numValues(source.rayOrigin[1]),
                numValues(source.rayOrigin[2]),
                numValues(source.rayAngle[0]),
                numValues(source.rayAngle[1]),
                numValues(source.rayEnergy),
            },
    };
}

template <typename Ctx>
inline model_core::Source toCore(Ctx&, const model_ir::SimpleUndulatorSource& source) {
    return model_core::SimpleUndulatorSource{
        .undulatorSigmaType = source.undulatorSigmaType,
        .undulatorLength    = source.undulatorLength,
        .electronSigmaX     = source.electronSigmaX,
        .electronSigmaXs    = source.electronSigmaXs,
        .electronSigmaY     = source.electronSigmaY,
        .electronSigmaYs    = source.electronSigmaYs,
        .depth              = source.depth,
        .photonEnergy       = source.photonEnergy,
        .polarization       = source.polarization,
    };
}

template <typename Ctx>
inline model_core::Source toCore(Ctx&, const model_ir::DipoleSource& source) {
    return model_core::DipoleSource{
        .bendingRadius                  = source.bendingRadius,
        .electronEnergyOrientation      = source.electronEnergyOrientation,
        .width                          = source.width,
        .height                         = source.height,
        .electronEnergy                 = source.electronEnergy,
        .criticalEnergy                 = source.criticalEnergy,
        .photonEnergy                   = source.photonEnergy,
        .verticalElectronBeamDivergence = source.verticalElectronBeamDivergence,
        .energySpread                   = source.energySpread,
        .horizontalDivergence           = source.horizontalDivergence,
    };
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
    // the kernel generates rays for point and product sources only, see genRay in Tracer/Kernel/Sources/Source.h
    if constexpr (!std::is_same_v<T, model_ir::PointSource> && !std::is_same_v<T, model_ir::ProductSource>)
        throw UnimplementedError() << "ray generation for any source but PointSource and ProductSource";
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
        if (entry.energies.size() != entry.refractiveIndices.size())
            throw InvalidInputError() << "MaterialRefractiveIndices: " << entry.energies.size() << " energies and " << entry.refractiveIndices.size()
                                      << " refractive indices, they must have the same size";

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
    if (std::holds_alternative<rayx::TraceModeSequential>(traceMode)) return static_cast<int>(numObjects);
    if (const auto* nonSeq = std::get_if<rayx::TraceModeNonSequential>(&traceMode))
        return nonSeq->maxEvents ? *nonSeq->maxEvents : static_cast<int>(8 + 2 * numObjects);
    throw InternalError() << "unknown TraceMode variant: index " << traceMode.index();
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
    auto d_sourceObjectIds           = upload(ctx, ctx.h_sourceObjectIds);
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
        .sequential     = std::holds_alternative<rayx::TraceModeSequential>(traceParams.traceMode),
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
        .sourceObjectIds = std::move(d_sourceObjectIds),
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
        .distributionValues        = std::move(ctx.d_distributionValues),
        .materialOffsets           = std::move(d_materialOffsets),
        .materialEnergies          = std::move(d_materialEnergies),
        .materialRefractiveIndices = std::move(d_materialRefractiveIndices),
    };
}

}  // namespace rayx::detail
