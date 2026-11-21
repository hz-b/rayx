#pragma once

/*
 *  rules:
 *  - alias ir until it diverges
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

template <typename Queue, typename Dev, typename Acc = alpaka::Acc<Dev>>
core::Beamline<Acc> toCore(Queue q, Dev& dev const ir::Beamline& beamline) {
    auto ctx = Context<Queue, Acc>{q};



    auto objectToGlobalTransform = [](const Object& object) -> glm::dmat4 {
        return std::visit([](const auto& obj) { return obj.globalTransform; }, object);
    };

    auto globalTransformToTransform = [](const glm::dmat4& mat) -> Transform {
        return Transform{.in = glm::inverse(mat), .out = mat};
    };

    auto globalTransforms = std::views::all(beamline.objects)
        | std::views::transform(objectToGlobalTransform)
        | std::views::transform(globalTransformToTransform)
        | std::ranges::to<std::vector>();

    auto d_transforms = alpaka::allocAsyncBufIfSupported<Transform, int32_t>(q, globalTransforms.size());
    alpaka::memcpy(q, d_transforms, alpaka::createView(devHost, globalTransforms, globalTransforms.size()));



    // TODO: element is now a variant. we need to unwrap SurfaceElement
    auto toElement = [](const Object& object) -> model0::Element {
        return std::get<model0::Element>(object);
    };

    auto beamlineElements = std::views::all(beamline.objects)
        | std::views::filter(isElement)
        | std::views::transform(toElement);

    auto toElementGeometry = [](const model0::Element& element) -> ElementGeometry {
        return ElementGeometry{
            .area = element.area,
            .curvature = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    auto toBehavior = [](const model0::Element& element) -> model0::Behavior {
        return element.behavior;
    };

    auto behaviorToDevice = [&q, &bufs](const model0::Behavior& behavior) -> Behavior {
        return behaviorToDevice(q, bufs, b);
    };

    auto h_elementGeometries = beamlineElements | std::views::transform(toElementGeometry) | std::ranges::to<std::vector>();
    auto d_elementGeometries = alpaka::allocAsyncBufIfSupported<ElementGeometry, int32_t>(q, h_elementGeometries.size());
    alpaka::memcpy(q, d_elementGeometries, alpaka::createView(devHost, h_elementGeometries, h_elementGeometries.size()));

    auto h_elementBehaviors = beamlineElements | std::views::transform(toBehavior) | std::views::transform(behaviorToDevice) | std::ranges::to<std::vector>();
    auto d_elementBehaviors = alpaka::allocAsyncBufIfSupported<Behavior, int32_t>(q, h_elementBehaviors.size());
    alpaka::memcpy(q, d_elementBehaviors, alpaka::createView(devHost, h_elementBehaviors, h_elementBehaviors.size()));

    auto h_elementObjectIds = std::views::all(beamline.objects)
        | std::views::enumerate
        | std::views::filter([](const auto& pair) { return isElement(pair.second); })
        | std::views::transform([](const auto& pair) { return static_cast<int>(pair.first); })
        | std::ranges::to<std::vector>();
    auto d_elementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_elementObjectIds.size());
    alpaka::memcpy(q, d_elementObjectIds, alpaka::createView(devHost, h_elementObjectIds, h_elementObjectIds.size()));



    auto toSource = [](const Object& object) -> model0::Source {
        return std::get<model0::Source>(object);
    };

    auto beamlineSources = std::views::all(beamline.objects)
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

    return Beamline {
        .transforms = d_transforms,
        .numObjects = static_cast<int>(beamline.objects.size()),

        // elements
        .elementGeometries = d_elementGeometries,
        .elementBehaviors = d_elementBehaviors,
        .elementObjectIds = d_elementObjectIds,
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
