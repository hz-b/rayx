#pragma once

/*
 *  what goes here:
 *  - reorganize the model to suit tracing
 *  - upload the model to the device
 */

#include <complex>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <variant>
#include <vector>

#include "model_core.h"
#include "model_ir.h"

namespace rayx::detail {

template <typename Queue, typename Acc>
struct Context {
    Queue q;
    alpaka::DevCpu devHost;
    alpaka::Dev<Acc> devAcc;

    std::vector<core::Buf<Acc, core::CoatingLayer>> coatings;       // one per coating
    std::vector<core::Buf<Acc, double>> distributionPrefixWeights;  // one per ValuesDistribution
    std::vector<core::Buf<Acc, double>> distributionValues;         // one per ValuesDistribution

    // host data that async copies read from. must stay alive until alpaka::wait(q).
    // moving the inner vectors (when the outer one grows) keeps their data pointers valid.
    std::vector<std::vector<double>> h_prefixWeights;
};

// deleted function, that catches missing implementations of toIr() and prevents infinite recursion
// when compiller tries to call this function, it is probably because an implementation of toCore() is missing for a type
template <typename Ctx, typename T>
inline void toCore(Ctx&, const T&) = delete;

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

template <typename Ctx>
inline core::Coating toCore(Ctx& ctx, const ir::Coating& coating) {
    // copied straight from the ir, which stays alive until alpaka::wait(q)
    auto d_coating = alpaka::allocAsyncBufIfSupported<core::CoatingLayer, int32_t>(ctx.q, static_cast<int32_t>(coating.size()));
    alpaka::memcpy(ctx.q, d_coating, alpaka::createView(ctx.devHost, coating, static_cast<int32_t>(coating.size())));

    // material indices need no conversion: the device material table has the same order as ir::BakedMaterialSet
    auto result = core::Coating{
        .layers    = alpaka::getPtrNative(d_coating),
        .numLayers = static_cast<int>(coating.size()),
    };
    ctx.coatings.push_back(std::move(d_coating));
    return result;
}

template <typename Ctx>
inline core::Behavior toCore(Ctx& ctx, const ir::MirrorBehavior& behavior) {
    return core::MirrorBehavior{
        .substrate = behavior.substrate,
        .coating   = toCore(ctx, behavior.coating),
    };
}

template <typename Ctx>
inline core::Behavior toCore(Ctx& ctx, const ir::FoilBehavior& behavior) {
    return core::FoilBehavior{
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating            = toCore(ctx, behavior.coating),
        .substrate          = behavior.substrate,
    };
}

template <typename Ctx>
inline core::Behavior toCore(Ctx& ctx, const ir::Behavior& behavior) {
    return std::visit(
        [&]<typename T>(const T& b) -> core::Behavior {
            if constexpr (variant_contains_v<T, core::Behavior>)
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
inline R toCore(Ctx& ctx, const ir::ValuesDistribution& dist) {
    const auto size = dist.values.size();

    if (dist.weights && dist.weights->size() != size) {
        alpaka::wait(ctx.q);
        throw std::invalid_argument("ValuesDistribution: weights must have the same size as values");
    }

    std::vector<double> prefixWeights(size);

    // TODO: these algorithms can actually run on device
    if (dist.weights)
        std::inclusive_scan(dist.weights->begin(), dist.weights->end(), prefixWeights.begin());
    else
        std::iota(prefixWeights.begin(), prefixWeights.end(), 1.0);

    // keep the host data alive until the async copy has finished
    const auto& h_prefixWeights = ctx.h_prefixWeights.emplace_back(std::move(prefixWeights));

    // alloc device buffers and transfer data. the values are copied straight from the ir
    auto d_prefixWeights = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, static_cast<int32_t>(size));
    auto d_values        = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, static_cast<int32_t>(size));
    alpaka::memcpy(ctx.q, d_prefixWeights, alpaka::createView(ctx.devHost, h_prefixWeights, static_cast<int32_t>(size)));
    alpaka::memcpy(ctx.q, d_values, alpaka::createView(ctx.devHost, dist.values, static_cast<int32_t>(size)));

    auto result = core::ValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .values        = alpaka::getPtrNative(d_values),
        .weightSum     = size > 0 ? h_prefixWeights.back() : 0.0,
        .size          = static_cast<int>(size),
    };
    ctx.distributionPrefixWeights.push_back(std::move(d_prefixWeights));
    ctx.distributionValues.push_back(std::move(d_values));
    return result;
}

template <typename Ctx>
inline core::Distribution toCore(Ctx& ctx, const ir::Distribution& dist) {
    return std::visit(
        [&]<typename T>(const T& d) -> core::Distribution {
            if constexpr (variant_contains_v<T, core::Distribution>)
                return d;
            else
                return toCore<core::Distribution>(ctx, d);
        },
        dist);
}

template <typename Ctx>
inline core::ProductDistribution toCore(Ctx& ctx, const ir::ProductDistribution& dist) {
    return std::visit(
        [&]<typename T>(const T& d) -> core::ProductDistribution {
            if constexpr (variant_contains_v<T, core::ProductDistribution>)
                return d;
            else
                return toCore<core::ProductDistribution>(ctx, d);
        },
        dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

template <typename Ctx>
inline core::Source toCore(Ctx& ctx, const ir::PointSource& source) {
    return core::PointSource{
        .numRays   = source.numRays,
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
inline core::Source toCore(Ctx& ctx, const ir::ProductSource& source) {
    return core::ProductSource{
        .numRaysPerCombination = source.numRaysPerCombination,
        .rayOffset             = source.rayOffset,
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
inline core::Source toCore(Ctx& ctx, const ir::SimpleUndulatorSource& source) {
    return core::SimpleUndulatorSource{
        undulatorSigmaType = source.undulatorSigmaType,
        undulatorLength = source.undulatorLength,
        electronSigmaX = source.electronSigmaX,
        electronSigmaXs = source.electronSigmaXs,
        electronSigmaY = source.electronSigmaY,
        electronSigmaYs = source.electronSigmaYs,
        depth = source.depth,
        photonEnergy = source.photonEnergy,
        polarization = source.polarization,
    };
}

template <typename Ctx>
inline core::Source toCore(Ctx& ctx, const ir::DipoleSource& source) {
    return core::DipoleSource{
        bendingRadius = source.bendingRadius,
        electronEnergyOrientation = source.electronEnergyOrientation,
        width = source.width,
        height = source.height,
        electronEnergy = source.electronEnergy,
        criticalEnergy = source.criticalEnergy,
        photonEnergy = source.photonEnergy,
        verticalElectronBeamDivergence = source.verticalElectronBeamDivergence,
        energySpread = source.energySpread,
        horizontalDivergence = source.horizontalDivergence,
    };
}

}  // namespace rayx::detail

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

/// host side of core::MaterialTable
struct HostMaterialTable {
    std::vector<int32_t> offsets;
    std::vector<double> energies;
    std::vector<std::complex<double>> refractiveIndices;
};

template <typename Ctx>
inline HostMaterialTable toHostMaterialTable(Ctx& ctx, const ir::BakedMaterialSet& bakedMaterialSet) {
    HostMaterialTable table;
    table.offsets.reserve(bakedMaterialSet.entries.size() + 1);
    table.offsets.push_back(0);

    for (const auto& entry : bakedMaterialSet.entries) {
        if (entry.energies.size() != entry.refractiveIndices.size()) {
            alpaka::wait(ctx.q);
            throw std::invalid_argument("MaterialSetEntry: energies and refractiveIndices must have the same size");
        }

        table.energies.insert(table.energies.end(), entry.energies.begin(), entry.energies.end());
        table.refractiveIndices.insert(table.refractiveIndices.end(), entry.refractiveIndices.begin(), entry.refractiveIndices.end());
        table.offsets.push_back(static_cast<int32_t>(table.energies.size()));
    }

    return table;
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

inline core::Transform toCore(const glm::dmat4& globalTransform) {
    return core::Transform{
        .in  = glm::inverse(globalTransform),
        .out = globalTransform,
    };
}

template <typename Acc, typename Queue, typename DevHost, typename DevAcc>
inline core::TraceParams<Acc> toCore(Queue q, DevHost devHost, DevAcc devAcc, const ir::TraceParams& traceParams) {
    auto ctx = Context<Queue, Acc>{
        .q                         = q,
        .devHost                   = devHost,
        .devAcc                    = devAcc,
        .coatings                  = {},
        .distributionPrefixWeights = {},
        .distributionValues        = {},
        .h_prefixWeights           = {},
    };

    const auto& beamline = traceParams.beamline;

    auto toIrTransform = [](const ir::Object& object) -> glm::dmat4 { return std::visit([](const auto& o) { return o.globalTransform; }, object); };

    std::vector<core::Transform> globalTransforms;
    globalTransforms.reserve(beamline.objects.size());
    for (const auto& object : beamline.objects) globalTransforms.push_back(toCore(toIrTransform(object)));

    auto d_transforms = alpaka::allocAsyncBufIfSupported<core::Transform, int32_t>(q, static_cast<int32_t>(globalTransforms.size()));
    alpaka::memcpy(q, d_transforms, alpaka::createView(ctx.devHost, globalTransforms, static_cast<int32_t>(globalTransforms.size())));

    auto isIrSurfaceElement = [](const ir::Object& object) { return ir::isSurfaceElement(object); };
    auto toIrSurfaceElement = [](const ir::Object& object) -> const ir::SurfaceElement& { return std::get<ir::SurfaceElement>(object); };
    auto irSurfaceElements = std::views::all(beamline.objects) | std::views::filter(isIrSurfaceElement) | std::views::transform(toIrSurfaceElement);

    auto toCoreElementGeometry = [](const ir::SurfaceElement& element) -> core::SurfaceElementGeometry {
        return core::SurfaceElementGeometry{
            .area       = element.area,
            .curvature  = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    // reserves use beamline.objects.size() as upper bound, the exact counts would need another pass
    std::vector<core::SurfaceElementGeometry> h_surfaceElementGeometries;
    h_surfaceElementGeometries.reserve(beamline.objects.size());
    for (const auto& element : irSurfaceElements) h_surfaceElementGeometries.push_back(toCoreElementGeometry(element));
    auto d_surfaceElementGeometries =
        alpaka::allocAsyncBufIfSupported<core::SurfaceElementGeometry, int32_t>(q, static_cast<int32_t>(h_surfaceElementGeometries.size()));
    alpaka::memcpy(q, d_surfaceElementGeometries,
                   alpaka::createView(ctx.devHost, h_surfaceElementGeometries, static_cast<int32_t>(h_surfaceElementGeometries.size())));

    auto toIrBehavior = [](const ir::SurfaceElement& element) -> const ir::Behavior& { return element.behavior; };

    auto toCoreBehavior = [&](const ir::Behavior& behavior) -> core::Behavior { return toCore(ctx, behavior); };

    std::vector<core::Behavior> h_surfaceElementBehaviors;
    h_surfaceElementBehaviors.reserve(beamline.objects.size());
    for (const auto& element : irSurfaceElements) h_surfaceElementBehaviors.push_back(toCoreBehavior(toIrBehavior(element)));
    auto d_surfaceElementBehaviors =
        alpaka::allocAsyncBufIfSupported<core::Behavior, int32_t>(q, static_cast<int32_t>(h_surfaceElementBehaviors.size()));
    alpaka::memcpy(q, d_surfaceElementBehaviors,
                   alpaka::createView(ctx.devHost, h_surfaceElementBehaviors, static_cast<int32_t>(h_surfaceElementBehaviors.size())));

    std::vector<int> h_surfaceElementObjectIds;
    h_surfaceElementObjectIds.reserve(beamline.objects.size());
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSurfaceElement(beamline.objects[i])) h_surfaceElementObjectIds.push_back(static_cast<int32_t>(i));
    auto d_surfaceElementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, static_cast<int32_t>(h_surfaceElementObjectIds.size()));
    alpaka::memcpy(q, d_surfaceElementObjectIds,
                   alpaka::createView(ctx.devHost, h_surfaceElementObjectIds, static_cast<int32_t>(h_surfaceElementObjectIds.size())));

    auto isIrSource = [](const ir::Object& object) { return ir::isSource(object); };

    auto toCoreSource = [&](const ir::Object& object) -> core::Source {
        return std::visit(
            [&]<typename T>(const T& o) -> core::Source {
                if constexpr (variant_contains_v<T, ir::Source>)
                    return toCore(ctx, o);
                else {
                    // should be unreachable because we filtered for sources
                    // but we need to return something to satisfy the compiler
                    alpaka::wait(q);
                    throw std::invalid_argument("toCoreSource: unknown ir::Source variant");
                }
            },
            object);
    };

    auto irSources = std::views::all(beamline.objects) | std::views::filter(isIrSource);

    std::vector<core::Source> h_sources;
    std::vector<int> sourceNumRays;
    h_sources.reserve(beamline.objects.size());
    for (const auto& source : irSources) {
        h_sources.push_back(toCoreSource(source));
    }
    auto d_sources = alpaka::allocAsyncBufIfSupported<core::Source, int32_t>(q, static_cast<int32_t>(h_sources.size()));
    alpaka::memcpy(q, d_sources, alpaka::createView(ctx.devHost, h_sources, static_cast<int32_t>(h_sources.size())));

    std::vector<int> h_sourceObjectIds;
    h_sourceObjectIds.reserve(beamline.objects.size());
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSource(beamline.objects[i])) h_sourceObjectIds.push_back(static_cast<int32_t>(i));
    auto d_sourceObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, static_cast<int32_t>(h_sourceObjectIds.size()));
    alpaka::memcpy(q, d_sourceObjectIds, alpaka::createView(ctx.devHost, h_sourceObjectIds, static_cast<int32_t>(h_sourceObjectIds.size())));

    // material tables
    const auto h_materials  = toHostMaterialTable(ctx, traceParams.bakedMaterialSet);
    auto d_materialOffsets  = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, static_cast<int32_t>(h_materials.offsets.size()));
    auto d_materialEnergies = alpaka::allocAsyncBufIfSupported<double, int32_t>(q, static_cast<int32_t>(h_materials.energies.size()));
    auto d_materialRefractiveIndices =
        alpaka::allocAsyncBufIfSupported<std::complex<double>, int32_t>(q, static_cast<int32_t>(h_materials.refractiveIndices.size()));
    alpaka::memcpy(q, d_materialOffsets, alpaka::createView(ctx.devHost, h_materials.offsets, static_cast<int32_t>(h_materials.offsets.size())));
    alpaka::memcpy(q, d_materialEnergies, alpaka::createView(ctx.devHost, h_materials.energies, static_cast<int32_t>(h_materials.energies.size())));
    alpaka::memcpy(q, d_materialRefractiveIndices,
                   alpaka::createView(ctx.devHost, h_materials.refractiveIndices, static_cast<int32_t>(h_materials.refractiveIndices.size())));

    // TODO: the 8*2*numObjects is kinda obscured here. put it at a cozy place
    auto toMaxEvents = [&](const ir::TraceMode& traceMode) -> int {
        if (std::holds_alternative<ir::TraceModeSequential>(traceMode)) return beamline.objects.size();
        if (const auto* nonSeq = std::get_if<ir::TraceModeNonSequential>(&traceMode)) {
            if (nonSeq->maxEvents) return *nonSeq->maxEvents;
            return 8 + 2 * beamline.objects.size();
        }
        alpaka::wait(q);
        throw std::invalid_argument("unknown TraceMode variant");
    };

    constexpr int DEFAULT_MAX_BATCH_SIZE = 1 << 17;  // 131072 rays per batch. TODO: compute good batch size based on SM count and memory usage

    // object record mask
    auto d_objectRecordMask = alpaka::allocAsyncBufIfSupported<bool, int32_t>(q, static_cast<int32_t>(traceParams.objectRecordMask.size()));
    auto h_objectRecordMask = std::make_unique<bool[]>(traceParams.objectRecordMask.size());
    for (size_t i = 0; i < traceParams.objectRecordMask.size(); ++i) h_objectRecordMask[i] = traceParams.objectRecordMask[i];
    alpaka::memcpy(q, d_objectRecordMask,
                   alpaka::createView(ctx.devHost, h_objectRecordMask.get(), static_cast<int32_t>(traceParams.objectRecordMask.size())));

    // wait for all async copies to finish before returning the beamline
    alpaka::wait(q);

    return core::TraceParams<Acc>{
        // meta data
        .seed           = traceParams.seed,
        .sequential     = std::holds_alternative<ir::TraceModeSequential>(traceParams.traceMode),
        .maxEvents      = toMaxEvents(traceParams.traceMode),
        .attrRecordMask = traceParams.attrRecordMask,
        .maxBatchSize   = traceParams.maxBatchSize.value_or(DEFAULT_MAX_BATCH_SIZE),  // 0 means "compute a good batch size"

        .transforms       = std::move(d_transforms),
        .objectRecordMask = std::move(d_objectRecordMask),
        .numObjects       = static_cast<int>(beamline.objects.size()),

        // elements
        .surfaceElementGeometries = std::move(d_surfaceElementGeometries),
        .surfaceElementBehaviors  = std::move(d_surfaceElementBehaviors),
        .surfaceElementObjectIds  = std::move(d_surfaceElementObjectIds),
        .numSurfaceElements       = static_cast<int>(h_surfaceElementGeometries.size()),

        // sources
        .sources         = std::move(d_sources),
        .sourceNumRays   = sourceNumRays,
        .sourceObjectIds = std::move(d_sourceObjectIds),
        .numSources      = static_cast<int>(h_sources.size()),

        // materials
        .materials =
            core::MaterialTable{
                .offsets           = alpaka::getPtrNative(d_materialOffsets),
                .energies          = alpaka::getPtrNative(d_materialEnergies),
                .refractiveIndices = alpaka::getPtrNative(d_materialRefractiveIndices),
                .numMaterials      = static_cast<int>(traceParams.bakedMaterialSet.entries.size()),
            },

        // additional resources for materials, coatings and distributions
        .coatings                  = std::move(ctx.coatings),
        .distributionPrefixWeights = std::move(ctx.distributionPrefixWeights),
        .distributionValues        = std::move(ctx.distributionValues),
        .materialOffsets           = std::move(d_materialOffsets),
        .materialEnergies          = std::move(d_materialEnergies),
        .materialRefractiveIndices = std::move(d_materialRefractiveIndices),
    };
}

}  // namespace rayx::detail
