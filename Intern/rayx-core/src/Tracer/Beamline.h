#pragma once

#include "model0.h"

namespace rayx::device {

template <typename Acc, typename T>
using Buf = alpaka::Buf<alpaka::Acc, T, alpaka::Dim<1>, int32_t>;

template <typename T>
struct Span {
    T* data;
    int size;
};

struct Transform {
    glm::dmat4 in;
    glm::dmat4 out;
};

using Area = rayx::Area;
using LimitedArea = rayx::LimitedArea;
using DiffractiveArea = rayx::DiffractiveArea;

struct CoatingLayer {
    int material;
    double thickness;
    double roughness;
};

using Coating = Span<CoatingLayer>;

using DetectorBehavior = rayx::DetectorBehavior;
using ApertureBehavior = rayx::ApertureBehavior;
using SlitBehavior = rayx::SlitBehavior;

struct FoilBehavior {
    int substrate;
    double substrateThickness;
    double substrateRoughness;
    Coating coating;
};

struct MirrorBehavior {
    Material substrate;
    Coating coating;
};

using GratingBehavior = rayx::GratingBehavior;
using RzpBehavior = rayx::RzpBehavior;
using CrystalBehavior = rayx::CrystalBehavior;

using Behavior = std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

struct ElementGeometry {
    Area area;
    Curvature curvature;
    SlopeError slopeError;
};

struct Beamline {
    Transform* transforms;
    ElementGeometry* elementGeometries;
    Behavior* elementBehaviors;
    int* elementObjectIds;
    Source* sources;
    int numObjects;
    int numElements;
    int numSources;
    int* materialIndices;
    double* materialTable;
    bool* objectRecordMask;
    RayAttrMask rayAttrRecordMask;
    int maxEvents;
};

template <typename Acc>
struct BeamlineResources {
    Buf<Acc, device::Transform> transforms;
    int numObjects;

    Buf<Acc, device::ElementGeometry> elementGeometries;
    Buf<Acc, device::Behavior> elementBehaviors;
    int numElements;

    Buf<Acc, Source> sources;
    int numSources;

    Buf<Acc, int32_t> materialIndices;
    Buf<Acc, double> materialTable;

    Buf<Acc, CoatingLayer> coatingLayers;
};

template <typename Acc>
struct Bufs {
    std::vector<Buf<Acc, CoatingLayer>> coatings;
};

template <typename Queue, typename Acc>
MirrorBehavior toElementBehavior(Queue& q, Bufs& bufs, const rayx::MirrorBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<CoatingLayer, int32_t>(q, behavior.coating.size());
    bufs.coatings.push_back(coating);

    alpaka::memcpy(q, *coating, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return MirrorBehavior{
        .substrate = behavior.substrate, // TODO: convert to device material index
        .coating = Span<CoatingLayer>{
            .data = alpaka::getPtrNative(*coating),
            .size = static_cast<int>(behavior.coating.size()),
        },
    };
}

template <typename Queue, typename Acc>
FoilBehavior toElementBehavior(Queue& q, Bufs& bufs, const rayx::FoilBehavior& behavior) {
    auto coating = alpaka::allocAsyncBufIfSupported<CoatingLayer, int32_t>(q, behavior.coating.size());
    bufs.coatings.push_back(coating);

    alpaka::memcpy(q, coatings, alpaka::createView(devHost, behavior.coating, behavior.coating.size()));

    return FoilBehavior{
        .substrate = behavior.substrate, // TODO: convert to device material index
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating = Span<CoatingLayer>{
            .data = alpaka::getPtrNative(coating),
            .size = static_cast<int>(behavior.coating.size()),
        },
    };
}

template <typename Queue, typename Acc, typename T>
Behavior toElementBehavior(Queue& q, Bufs<Acc>& bufs, const T& behavior) {
    return behavior;
}

template <typename Queue, typename Acc>
BeamlineResources<Acc> toDevice(Queue& q, const rayx::Beamline& beamline) {
    Bufs<Acc> bufs;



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



    auto objectToElement = [](const Object& object) -> rayx::Element {
        return std::get<rayx::Element>(object);
    };

    auto beamlineElements = std::views::all(beamline.objects)
        | std::views::filter(isElement)
        | std::views::transform(objectToElement);

    auto toElementGeometry = [](const rayx::Element& element) -> ElementGeometry {
        return ElementGeometry{
            .area = element.area,
            .curvature = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    auto toElementBehavior = [&q, &bufs](const rayx::Element& element) -> Behavior {
        return std::visit([&](const auto& behavior) { return toElementBehavior(q, bufs, behavior); }, element.behavior);
    };

    auto h_elementGeometries = beamlineElements | std::views::transform(toElementGeometry) | std::ranges::to<std::vector>();
    auto d_elementGeometries = alpaka::allocAsyncBufIfSupported<ElementGeometry, int32_t>(q, h_elementGeometries.size());
    alpaka::memcpy(q, d_elementGeometries, alpaka::createView(devHost, h_elementGeometries, h_elementGeometries.size()));

    auto h_elementBehaviors = beamlineElements | std::views::transform(toElementBehavior) | std::ranges::to<std::vector>();
    auto d_elementBehaviors = alpaka::allocAsyncBufIfSupported<Behavior, int32_t>(q, h_elementBehaviors.size());
    alpaka::memcpy(q, d_elementBehaviors, alpaka::createView(devHost, h_elementBehaviors, h_elementBehaviors.size()));

    auto h_elementObjectIds = std::views::all(beamline.objects)
        | std::views::enumerate
        | std::views::filter([](const auto& pair) { return isElement(pair.second); })
        | std::views::transform([](const auto& pair) { return static_cast<int>(pair.first); })
        | std::ranges::to<std::vector>();
    auto d_elementObjectIds = alpaka::allocAsyncBufIfSupported<int32_t, int32_t>(q, h_elementObjectIds.size());
    alpaka::memcpy(q, d_elementObjectIds, alpaka::createView(devHost, h_elementObjectIds, h_elementObjectIds.size()));



    return BeamlineResources {
        .transforms = d_transforms,
        .numObjects = static_cast<int>(beamline.objects.size()),
        .elementGeometries = d_elementGeometries,
        .elementBehaviors = d_elementBehaviors,
        .elementObjectIds = d_elementObjectIds,
        .numElements = static_cast<int>(h_elementGeometries.size()),
        .coatingLayers = bufs.coatings,
    };
}

}
