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

#include "model_ir.h"
#include "model_core.h"

namespace rayx::detail {

template <typename Queue, typename Acc>
struct Context {
    Queue q;
    core::Bufs<Acc> bufs;

    std::vector<Buf<Acc, CoatingLayer>> coatings;               // one per coating
    std::vector<Buf<Acc, double>> distributionPrefixWeights;    // one per ValuesDistribution
    std::vector<Buf<Acc, double>> distributionValues;           // one per ValuesDistribution

    // host data that async copies read from. must stay alive until alpaka::wait(q).
    // moving the inner vectors (when the outer one grows) keeps their data pointers valid.
    std::vector<std::vector<double>> h_prefixWeights;
};

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

template <typename Ctx>
core::Coating toCore(Ctx& ctx, const ir::Coating& coating) {
    // copied straight from the ir, which stays alive until alpaka::wait(q)
    auto d_coating = alpaka::allocAsyncBufIfSupported<core::CoatingLayer, int32_t>(ctx.q, coating.size());
    alpaka::memcpy(ctx.q, d_coating, alpaka::createView(devHost, coating, coating.size()));

    // material indices need no conversion: the device material table has the same order as ir::BakedMaterialSet
    auto result = core::Coating{
        .layers = alpaka::getPtrNative(d_coating),
        .numLayers = static_cast<int>(coating.size()),
    };
    ctx.bufs.coatings.push_back(std::move(d_coating));
    return result;
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::MirrorBehavior& behavior) {
    return core::MirrorBehavior{
        .substrate = behavior.substrate,
        .coating = toCore(ctx, behavior.coating),
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::FoilBehavior& behavior) {
    return core::FoilBehavior{
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating = toCore(ctx, behavior.coating),
        .substrate = behavior.substrate,
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::Behavior& behavior) {
    return std::visit([&]<typename T>(const T& b) -> core::Behavior {
        if constexpr (variant_contains_v<T, core::Behavior>) return b;
        else return toCore(ctx, b);
    }, behavior);
}

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

template <typename R, typename Ctx>
R toCore(Ctx& ctx, const ir::ValuesDistribution& dist) {
    const auto size = dist.values.size();

    if (dist.weights && dist.weights->size() != size)
        throw std::invalid_argument("ValuesDistribution: weights must have the same size as values");

    std::vector<double> prefixWeights(size);

    if (dist.weights)
        std::inclusive_scan(dist.weights->begin(), dist.weights->end(), prefixWeights.begin());
    else
        std::iota(prefixWeights.begin(), prefixWeights.end(), 1.0);

    // keep the host data alive until the async copy has finished
    const auto& h_prefixWeights = ctx.h_prefixWeights.emplace_back(std::move(prefixWeights));

    // alloc device buffers and transfer data. the values are copied straight from the ir
    auto d_prefixWeights = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    auto d_values = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    alpaka::memcpy(ctx.q, d_prefixWeights, alpaka::createView(devHost, h_prefixWeights, size));
    alpaka::memcpy(ctx.q, d_values, alpaka::createView(devHost, dist.values, size));

    auto result = core::ValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .values        = alpaka::getPtrNative(d_values),
        .weightSum     = size > 0 ? h_prefixWeights.back() : 0.0,
        .size          = static_cast<int>(size),
    };
    ctx.bufs.distributionPrefixWeights.push_back(std::move(d_prefixWeights));
    ctx.bufs.distributionValues.push_back(std::move(d_values));
    return result;
}

template <typename Ctx>
core::Distribution toCore(Ctx& ctx, const ir::Distribution& dist) {
    return std::visit([&]<typename T>(const T& d) -> core::Distribution {
        if constexpr (variant_contains_v<T, core::Distribution>) return d;
        else return toCore<core::Distribution>(ctx, d);
    }, dist);
}

template <typename Ctx>
core::ProductDistribution toCore(Ctx& ctx, const ir::ProductDistribution& dist) {
    return std::visit([&]<typename T>(const T& d) -> core::ProductDistribution {
        if constexpr (variant_contains_v<T, core::ProductDistribution>) return d;
        else return toCore<core::ProductDistribution>(ctx, d);
    }, dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::PointSource& source) {
    return core::PointSource{
        .numRays = source.numRays,
        .rayOffset = source.rayOffset,
        .rayOrigin = {
            toCore(ctx, source.rayOrigin[0]),
            toCore(ctx, source.rayOrigin[1]),
            toCore(ctx, source.rayOrigin[2]),
        },
        .rayAngle = {
            toCore(ctx, source.rayAngle[0]),
            toCore(ctx, source.rayAngle[1]),
        },
        .photonEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::ProductSource& source) {
    return core::ProductSource{
        .numRaysPerCombination = source.numRaysPerCombination,
        .rayOffset = source.rayOffset,
        .rayOrigin = {
            toCore(ctx, source.rayOrigin[0]),
            toCore(ctx, source.rayOrigin[1]),
            toCore(ctx, source.rayOrigin[2]),
        },
        .rayAngle = {
            toCore(ctx, source.rayAngle[0]),
            toCore(ctx, source.rayAngle[1]),
        },
        .photonEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::Source& source) {
    return std::visit([&]<typename T>(const T& s) -> core::Source {
        if constexpr (variant_contains_v<T, core::Source>) return s;
        else return toCore(ctx, s);
    }, source);
}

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
inline HostMaterialTable toHostMaterialTable(Context& ctx, const ir::BakedMaterialSet& bakedMaterialSet) {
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
        .in = glm::inverse(globalTransform),
        .out = globalTransform,
    };
}

template <typename Queue, typename Dev, typename Acc = alpaka::Acc<Dev>>
core::Beamline<Acc> toCore(Queue q, [[maybe_unused]] Dev& dev, const ir::Beamline& beamline, const ir::BakedMaterialSet& bakedMaterialSet) {
    auto ctx = Context<Queue, Acc>{
        .q = q,
        .bufs = core::Bufs<Acc>{
            .coatings = {},
            .distributionPrefixWeights = {},
            .distributionValues = {},

        },
        .h_prefixWeights = {},
    };




    auto toIrTransform = [](const ir::Object& object) -> glm::dmat4 {
        return std::visit([](const auto& o) { return o.globalTransform; }, object);
    };

    std::vector<core::Transform> globalTransforms;
    globalTransforms.reserve(beamline.objects.size());
    for (const auto& object : beamline.objects) globalTransforms.push_back(toCore(toIrTransform(object)));

    auto d_transforms = alpaka::allocAsyncBufIfSupported<core::Transform, int32_t>(q, globalTransforms.size());
    alpaka::memcpy(q, d_transforms, alpaka::createView(devHost, globalTransforms, globalTransforms.size()));



    auto isIrSurfaceElement = [](const ir::Object& object) { return ir::isSurfaceElement(object); };

    auto toIrSurfaceElement = [](const ir::Object& object) -> const ir::SurfaceElement& {
        return std::get<ir::SurfaceElement>(object);
    };

    auto irSurfaceElements = std::views::all(beamline.objects)
        | std::views::filter(isIrSurfaceElement)
        | std::views::transform(toIrSurfaceElement);

    auto toCoreElementGeometry = [](const ir::SurfaceElement& element) -> core::SurfaceElementGeometry {
        return core::SurfaceElementGeometry{
            .area = element.area,
            .curvature = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    // reserves use beamline.objects.size() as upper bound, the exact counts would need another pass
    std::vector<core::SurfaceElementGeometry> h_surfaceElementGeometries;
    h_surfaceElementGeometries.reserve(beamline.objects.size());
    for (const auto& element : irSurfaceElements) h_surfaceElementGeometries.push_back(toCoreElementGeometry(element));
    auto d_surfaceElementGeometries = alpaka::allocAsyncBufIfSupported<core::SurfaceElementGeometry, int32_t>(q, h_surfaceElementGeometries.size());
    alpaka::memcpy(q, d_surfaceElementGeometries, alpaka::createView(devHost, h_surfaceElementGeometries, h_surfaceElementGeometries.size()));

    auto toIrBehavior = [](const ir::SurfaceElement& element) -> const ir::Behavior& {
        return element.behavior;
    };

    auto toCoreBehavior = [&](const ir::Behavior& behavior) -> core::Behavior {
        return toCore(ctx, behavior);
    };

    std::vector<core::Behavior> h_surfaceElementBehaviors;
    h_surfaceElementBehaviors.reserve(beamline.objects.size());
    for (const auto& element : irSurfaceElements) h_surfaceElementBehaviors.push_back(toCoreBehavior(toIrBehavior(element)));
    auto d_surfaceElementBehaviors = alpaka::allocAsyncBufIfSupported<core::Behavior, int32_t>(q, h_surfaceElementBehaviors.size());
    alpaka::memcpy(q, d_surfaceElementBehaviors, alpaka::createView(devHost, h_surfaceElementBehaviors, h_surfaceElementBehaviors.size()));

    std::vector<int> h_surfaceElementObjectIds;
    h_surfaceElementObjectIds.reserve(beamline.objects.size());
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSurfaceElement(beamline.objects[i])) h_surfaceElementObjectIds.push_back(static_cast<int>(i));
    auto d_surfaceElementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_surfaceElementObjectIds.size());
    alpaka::memcpy(q, d_surfaceElementObjectIds, alpaka::createView(devHost, h_surfaceElementObjectIds, h_surfaceElementObjectIds.size()));



    auto isIrSource = [](const ir::Object& object) { return ir::isSource(object); };

    // visits the object directly, so the source is not copied into an ir::Source first
    auto toCoreSource = [&](const ir::Object& object) -> core::Source {
        return std::visit([&]<typename T>(const T& o) -> core::Source {
            if constexpr (variant_contains_v<T, core::Source>) return o;
            else return toCore(ctx, o);
        }, object);
    };

    auto irSources = std::views::all(beamline.objects)
        | std::views::filter(isIrSource);

    std::vector<core::Source> h_sources;
    h_sources.reserve(beamline.objects.size());
    for (const auto& source : irSources) h_sources.push_back(toCoreSource(source));
    auto d_sources = alpaka::allocAsyncBufIfSupported<core::Source, int32_t>(q, h_sources.size());
    alpaka::memcpy(q, d_sources, alpaka::createView(devHost, h_sources, h_sources.size()));

    std::vector<int> h_sourceObjectIds;
    h_sourceObjectIds.reserve(beamline.objects.size());
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSource(beamline.objects[i])) h_sourceObjectIds.push_back(static_cast<int>(i));
    auto d_sourceObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_sourceObjectIds.size());
    alpaka::memcpy(q, d_sourceObjectIds, alpaka::createView(devHost, h_sourceObjectIds, h_sourceObjectIds.size()));



    // material tables
    const auto h_materials = toHostMaterialTable(ctx, bakedMaterialSet);
    auto d_materialOffsets = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_materials.offsets.size());
    auto d_materialEnergies = alpaka::allocAsyncBufIfSupported<double, int32_t>(q, h_materials.energies.size());
    auto d_materialRefractiveIndices = alpaka::allocAsyncBufIfSupported<std::complex<double>, int32_t>(q, h_materials.refractiveIndices.size());
    alpaka::memcpy(q, d_materialOffsets, alpaka::createView(devHost, h_materials.offsets, h_materials.offsets.size()));
    alpaka::memcpy(q, d_materialEnergies, alpaka::createView(devHost, h_materials.energies, h_materials.energies.size()));
    alpaka::memcpy(q, d_materialRefractiveIndices, alpaka::createView(devHost, h_materials.refractiveIndices, h_materials.refractiveIndices.size()));



    // wait for all async copies to finish before returning the beamline
    alpaka::wait(q);

    return core::Beamline<Acc>{
        .transforms = std::move(d_transforms),
        .numObjects = static_cast<int>(beamline.objects.size()),

        // elements
        .surfaceElementGeometries = std::move(d_surfaceElementGeometries),
        .surfaceElementBehaviors = std::move(d_surfaceElementBehaviors),
        .surfaceElementObjectIds = std::move(d_surfaceElementObjectIds),
        .numSurfaceElements = static_cast<int>(h_surfaceElementGeometries.size()),

        // sources
        .sources = std::move(d_sources),
        .sourceObjectIds = std::move(d_sourceObjectIds),
        .numSources = static_cast<int>(h_sources.size()),

        // materials
        .materials = core::MaterialTable{
            .offsets = alpaka::getPtrNative(d_materialOffsets),
            .energies = alpaka::getPtrNative(d_materialEnergies),
            .refractiveIndices = alpaka::getPtrNative(d_materialRefractiveIndices),
            .numMaterials = static_cast<int>(bakedMaterialSet.entries.size()),
        },

        // additional resources for materials, coatings and distributions
        .coatings = std::move(ctx.bufs.coatings),
        .distributionPrefixWeights = std::move(ctx.bufs.distributionPrefixWeights),
        .distributionValues = std::move(ctx.bufs.distributionValues),
        .materialOffsets = std::move(d_materialOffsets),
        .materialEnergies = std::move(d_materialEnergies),
        .materialRefractiveIndices = std::move(d_materialRefractiveIndices),
    };
}

}
