#pragma once

/*
 *  what goes here:
 *  - reorganize the model to suit tracing
 *  - upload the model to the device
 */

#include "model_ir.h"
#include "model_core.h"

namespace rayx::detail::device {

template <typename Queue, typename Acc>
struct Context {
    Queue q;
    Bufs<Acc> bufs;
};

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::MirrorBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<CoatingLayer, int32_t>(ctx.q, behavior.coating.size());
    ctx.bufs.coatings.push_back(coating);

    // TODO: convert to device material index
    // alpaka::memcpy(ctx.q, *coating, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return MirrorBehavior{
        .substrate = behavior.substrate,
        .coatingLayers = alpaka::getPtrNative(*coating),
        .numCoatingLayers = static_cast<int>(behavior.coating.size()),
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::FoilBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<CoatingLayer, int32_t>(ctx.q, behavior.coating.size());
    ctx.bufs.coatings.push_back(coating);

    // TODO: convert to device material index
    // alpaka::memcpy(ctx.q, coatings, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return FoilBehavior{
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coatingLayers = alpaka::getPtrNative(*coating),
        .numCoatingLayers = static_cast<int>(behavior.coating.size()),
        .substrate = behavior.substrate,
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::Behavior& behavior) {
    return std::visit([&](const auto& b) {
        if constexpr (variant_contains_v<T, Behavior>) return b;
        else return toCore(ctx, b);
    }, behavior);
}

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

template <typename R, typename Ctx>
R toCore(Ctx& ctx, const ir::ValuesDistribution& dist) {
    const auto size = static_cast<int>(dist.values.size());

    std::vector<double> prefixWeights(dist.values.size());

    if (dist.weights)
        std::inclusive_scan(dist.weights.begin(), dist.weights.end(), prefixWeights.begin());
    else
        std::iota(prefixWeights.begin(), prefixWeights.end(), 1.0);

    // alloc device buffers and transfer data
    const auto index = energyDistributionListIndex++;
    auto d_prefixWeights = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    auto d_values = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    ctx.bufs.valuesDistributionPrefixWeights.push_back(d_prefixWeights);
    ctx.bufs.valuesDistributionValues.push_back(d_values);
    alpaka::memcpy(ctx.q, d_prefixWeights, alpaka::createView(devHost, prefixWeights, size));
    alpaka::memcpy(ctx.q, d_values, alpaka::createView(devHost, dist.values, size));

    return ValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .energies      = alpaka::getPtrNative(d_values),
        .weightSum     = prefixWeights.back(),
        .size          = size,
    };
}

template <typename Ctx>
core::Distribution toCore(Ctx& ctx, const ir::Distribution& dist) {
    return std::visit([&](const auto& d) {
        if constexpr (variant_contains_v<T, core::Distribution>) return d;
        else return distributionToDevice<core::Distribution>(ctx, d);
    }, dist);
}

template <typename Ctx>
core::ProductDistribution toCore(Ctx& ctx, const ir::ProductDistribution& dist) {
    return std::visit([&](const auto& d) {
        if constexpr (variant_contains_v<T, core::ProductDistribution>) return d;
        else return toCore<core::ProductDistribution>(ctx, d);
    }, dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::PointSource& source) {
    return PointSource{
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
        .rayEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::ProductSource& source) {
    return ProductSource{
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
        .rayEnergy = toCore(ctx, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Ctx>
core::Source toCore(Ctx& ctx, const ir::Source& source) {
    return std::visit([&](const auto& s) {
        if constexpr (variant_contains_v<T, core::Source>) return s;
        else return sourceToDevice(ctx, s);
    }, source);
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

core::Transform toCore(const ir::Transform& transform) {
    return Transform{
        .in = glm::inverse(transform.in),
        .out = transform.out,
    };
}

template <typename Queue, typename Dev, typename Acc = alpaka::Acc<Dev>>
core::Beamline<Acc> toCore(Queue q, Dev& dev const ir::Beamline& beamline) {
    auto ctx = Context<Queue, Acc>{q};



    auto toIrTransform = [](const ir::Object& object) -> glm::dmat4 {
        return std::visit([](const auto& o) { return o.globalTransform; }, object);
    };

    auto globalTransforms = std::views::all(beamline.objects)
        | std::views::transform(toIrTransform)
        | std::views::transform(toCore)
        | std::ranges::to<std::vector>();

    auto d_transforms = alpaka::allocAsyncBufIfSupported<Transform, int32_t>(q, globalTransforms.size());
    alpaka::memcpy(q, d_transforms, alpaka::createView(devHost, globalTransforms, globalTransforms.size()));



    auto toIrSurfaceElement = [&](const ir::Object& object) -> const ir::SurfaceElement& {
        return std::visit([](const auto& e) -> const ir::SurfaceElement& {
            return e;
        }, object);
    };

    auto irSurfaceElements = std::views::all(beamline.objects)
        | std::views::filter(ir::isSurfaceElement)
        | std::views::transform(toIrSurfaceElement);

    auto toCoreElementGeometry = [](const ir::SurfaceElement& element) -> core::SurfaceElementGeometry {
        return SurfaceElementGeometry{
            .area = element.area,
            .curvature = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    auto h_surfaceElementGeometries = irSurfaceElements | std::views::transform(toSurfaceElementGeometry) | std::ranges::to<std::vector>();
    auto d_surfaceElementGeometries = alpaka::allocAsyncBufIfSupported<SurfaceElementGeometry, int32_t>(q, h_surfaceElementGeometries.size());
    alpaka::memcpy(q, d_surfaceElementGeometries, alpaka::createView(devHost, h_surfaceElementGeometries, h_surfaceElementGeometries.size()));

    auto toIrBehavior = [](const ir::SurfaceElement& element) -> const ir::Behavior& {
        return element.behavior;
    };

    auto toCoreBehavior = [&](const ir::Behavior& behavior) -> core::Behavior {
        return toCore(ctx, behavior);
    };

    auto h_surfaceElementBehaviors = irSurfaceElements
        | std::views::transform(toIrBehavior) | std::views::transform(toCoreBehavior) | std::ranges::to<std::vector>();
    auto d_surfaceElementBehaviors = alpaka::allocAsyncBufIfSupported<Behavior, int32_t>(q, h_surfaceElementBehaviors.size());
    alpaka::memcpy(q, d_surfaceElementBehaviors, alpaka::createView(devHost, h_surfaceElementBehaviors, h_surfaceElementBehaviors.size()));

    auto h_surfaceElementObjectIds = std::views::all(beamline.objects)
        // TODO: apple-clang does not yet support std::views::enumerate
        | std::views::enumerate
        | std::views::filter([](const auto& pair) { return ir::isSurfaceElement(pair.second); })
        | std::views::transform([](const auto& pair) { return static_cast<int>(pair.first); })
        | std::ranges::to<std::vector>();
    auto d_surfaceElementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_surfaceElementObjectIds.size());
    alpaka::memcpy(q, d_surfaceElementObjectIds, alpaka::createView(devHost, h_surfaceElementObjectIds, h_surfaceElementObjectIds.size()));



    auto toIrSource = [&](const ir::Object& object) -> const ir::Source& {
        return std::visit([](const auto& e) -> const ir::Source& {
            return e;
        }, object);
    };

    auto irSources = std::views::all(beamline.objects)
        | std::views::filter(isSource)
        | std::views::transform(toSource);

    auto distributionToDevice = [&q, &bufs](const model0::Distribution& dist) -> Distribution {
        return distributionToDevice(q, bufs, dist);
    };

    auto sourceToDevice = [&q, &bufs](const model0::Source& source) -> Source {
        return sourceToDevice(q, bufs, src);
    };

    auto h_beamlineSources = beamlineSources | std::views::transform(sourceToDevice) | std::ranges::to<std::vector>();
    auto d_source = alpaka::allocAsyncBufIfSupported<Source, int32_t>(q, h_beamlineSources.size());
    alpaka::memcpy(q, d_sources, alpaka::createView(devHost, h_beamlineSources, h_beamlineSources.size()));

    // TODO: material table and indices

    // wait for all async copies to finish before returning the beamline
    alpaka::wait(q);

    return Beamline {
        .transforms = d_transforms,
        .numObjects = static_cast<int>(beamline.objects.size()),

        // elements
        .surfaceElementGeometries = d_elementGeometries,
        .surfaceElementBehaviors = d_elementBehaviors,
        .surfaceElementObjectIds = d_elementObjectIds,
        .numElements = static_cast<int>(h_elementGeometries.size()),

        // sources
        .sources = d_sources,
        .sourceObjectIds = d_sourceObjectIds,
        .numSources = static_cast<int>(h_beamlineSources.size()),

        // additional resources for materials and coatings
        .bufs = bufs;
    };
}

}
