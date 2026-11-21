#pragma once

/*
 *  what goes here:
 *  - reorganize the model to suit tracing
 *  - upload the model to the device
 */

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

    // host data that async copies read from. must stay alive until alpaka::wait(q).
    // moving the inner vectors (when the outer one grows) keeps their data pointers valid.
    std::vector<std::vector<double>> hostPrefixWeights;
};

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::MirrorBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<core::CoatingLayer, int32_t>(ctx.q, behavior.coating.size());
    ctx.bufs.coatings.push_back(coating);
    alpaka::memcpy(ctx.q, *coating, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return core::MirrorBehavior{
        .substrate = behavior.substrate,
        .coating = core::Coating{
            .layers = alpaka::getPtrNative(*coating),
            .numLayers = static_cast<int>(behavior.coating.size()),
        },
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::FoilBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<core::CoatingLayer, int32_t>(ctx.q, behavior.coating.size());
    ctx.bufs.coatings.push_back(coating);
    alpaka::memcpy(ctx.q, coatings, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return core::FoilBehavior{
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating = core::Coating{
            .layers = alpaka::getPtrNative(*coating),
            .numLayers = static_cast<int>(behavior.coating.size()),
        },
        .substrate = behavior.substrate,
    };
}

template <typename Ctx>
core::Behavior toCore(Ctx& ctx, const ir::Behavior& behavior) {
    return std::visit([&]<typename T>(const T& b) -> core::Behavior {
        if constexpr (misc::variant_contains_v<T, core::Behavior>) return b;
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
        std::inclusive_scan(dist.weights->begin(), dist.weights->end(), prefixWeights.begin());
    else
        std::iota(prefixWeights.begin(), prefixWeights.end(), 1.0);

    // keep the host data alive until the async copy has finished
    const auto& h_prefixWeights = ctx.hostPrefixWeights.emplace_back(std::move(prefixWeights));

    // alloc device buffers and transfer data
    auto d_prefixWeights = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    auto d_values = alpaka::allocAsyncBufIfSupported<double, int32_t>(ctx.q, size);
    ctx.bufs.valuesDistributionPrefixWeights.push_back(d_prefixWeights);
    ctx.bufs.valuesDistributionValues.push_back(d_values);
    alpaka::memcpy(ctx.q, d_prefixWeights, alpaka::createView(devHost, h_prefixWeights, size));
    alpaka::memcpy(ctx.q, d_values, alpaka::createView(devHost, dist.values, size));

    return core::ValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .values        = alpaka::getPtrNative(d_values),
        .weightSum     = h_prefixWeights.back(),
        .size          = size,
    };
}

template <typename Ctx>
core::Distribution toCore(Ctx& ctx, const ir::Distribution& dist) {
    return std::visit([&]<typename T>(const T& d) -> core::Distribution {
        if constexpr (misc::variant_contains_v<T, core::Distribution>) return d;
        else return toCore<core::Distribution>(ctx, d);
    }, dist);
}

template <typename Ctx>
core::ProductDistribution toCore(Ctx& ctx, const ir::ProductDistribution& dist) {
    return std::visit([&]<typename T>(const T& d) -> core::ProductDistribution {
        if constexpr (misc::variant_contains_v<T, core::ProductDistribution>) return d;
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
        if constexpr (misc::variant_contains_v<T, core::Source>) return s;
        else return toCore(ctx, s);
    }, source);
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
core::Beamline<Acc> toCore(Queue q, [[maybe_unused]] Dev& dev, const ir::Beamline& beamline) {
    auto ctx = Context<Queue, Acc>{.q = q, .bufs = {}, .hostPrefixWeights = {}};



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

    std::vector<core::SurfaceElementGeometry> h_surfaceElementGeometries;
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
    for (const auto& element : irSurfaceElements) h_surfaceElementBehaviors.push_back(toCoreBehavior(toIrBehavior(element)));
    auto d_surfaceElementBehaviors = alpaka::allocAsyncBufIfSupported<core::Behavior, int32_t>(q, h_surfaceElementBehaviors.size());
    alpaka::memcpy(q, d_surfaceElementBehaviors, alpaka::createView(devHost, h_surfaceElementBehaviors, h_surfaceElementBehaviors.size()));

    std::vector<int> h_surfaceElementObjectIds;
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSurfaceElement(beamline.objects[i])) h_surfaceElementObjectIds.push_back(static_cast<int>(i));
    auto d_surfaceElementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_surfaceElementObjectIds.size());
    alpaka::memcpy(q, d_surfaceElementObjectIds, alpaka::createView(devHost, h_surfaceElementObjectIds, h_surfaceElementObjectIds.size()));



    auto isIrSource = [](const ir::Object& object) { return ir::isSource(object); };

    auto toIrSource = [](const ir::Object& object) -> ir::Source {
        return std::visit([]<typename T>(const T& o) -> ir::Source {
            return o;
        }, object);
    };

    auto irSources = std::views::all(beamline.objects)
        | std::views::filter(isIrSource)
        | std::views::transform(toIrSource);

    std::vector<core::Source> h_sources;
    for (const auto& source : irSources) h_sources.push_back(toCore(ctx, source));
    auto d_sources = alpaka::allocAsyncBufIfSupported<core::Source, int32_t>(q, h_sources.size());
    alpaka::memcpy(q, d_sources, alpaka::createView(devHost, h_sources, h_sources.size()));

    std::vector<int> h_sourceObjectIds;
    for (size_t i = 0; i < beamline.objects.size(); ++i)
        if (ir::isSource(beamline.objects[i])) h_sourceObjectIds.push_back(static_cast<int>(i));
    auto d_sourceObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_sourceObjectIds.size());
    alpaka::memcpy(q, d_sourceObjectIds, alpaka::createView(devHost, h_sourceObjectIds, h_sourceObjectIds.size()));



    // TODO: upload material table and indices to device



    // wait for all async copies to finish before returning the beamline
    alpaka::wait(q);

    return core::Beamline<Acc>{
        .transforms = d_transforms,
        .numObjects = static_cast<int>(beamline.objects.size()),

        // elements
        .surfaceElementGeometries = d_surfaceElementGeometries,
        .surfaceElementBehaviors = d_surfaceElementBehaviors,
        .surfaceElementObjectIds = d_surfaceElementObjectIds,
        .numSurfaceElements = static_cast<int>(h_surfaceElementGeometries.size()),

        // sources
        .sources = d_sources,
        .sourceObjectIds = d_sourceObjectIds,
        .numSources = static_cast<int>(h_sources.size()),

        // additional resources for materials and coatings
        .bufs = std::move(ctx.bufs),
    };
}

}
