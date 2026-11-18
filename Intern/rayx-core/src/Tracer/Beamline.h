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

//TODO: Curvature

using SlopeError = rayx::SlopeError;

struct ElementGeometry {
    Area area;
    Curvature curvature;
    SlopeError slopeError;
};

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

// struct Beamline {
//     Transform* transforms;
//     ElementGeometry* elementGeometries;
//     Behavior* elementBehaviors;
//     int* elementObjectIds;
//     Source* sources;
//     int numObjects;
//     int numElements;
//     int numSources;
//     int* materialIndices;
//     double* materialTable;
//     bool* objectRecordMask;
//     RayAttrMask rayAttrRecordMask;
//     int maxEvents;
// };



using UniformDistribution = rayx::UniformDistribution;
using GaussianDistribution = rayx::GaussianDistribution;

struct ValuesDistribution {
    double* __restrict prefixWeights;
    double* __restrict values;
    double weightSum;
    int size;
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, ValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution>;

struct PointSource {
    int numRays;
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution photonEnergy;
    LocalElectricField polarization;
};

struct ProductSource {
    int numRaysPerCombination;
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution photonEnergy;
    LocalElectricField polarization;
};

using SimpleUndulatorSource = rayx::SimpleUndulatorSource;
using DipoleSource = rayx::DipoleSource;

using Source = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;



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
MirrorBehavior behaviorToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::MirrorBehavior& behavior) {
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
FoilBehavior behaviorToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::FoilBehavior& behavior) {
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
Behavior behaviorToDevice(Queue& q, Bufs<Acc>& bufs, const T& behavior) {
    return behavior;
}

template <typename R, typename Queue, typename Acc>
R distributionToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::ValuesDistribution& dist) {
    const auto size = static_cast<int>(dist.values.size());

    std::vector<double> prefixWeights(dist.values.size());

    if (dist.weights)
        std::inclusive_scan(dist.weights.begin(), dist.weights.end(), prefixWeights.begin());
    else
        std::iota(prefixWeights.begin(), prefixWeights.end(), 1.0);

    // alloc device buffers and transfer data
    const auto index = energyDistributionListIndex++;
    auto d_prefixWeights = alpaka::allocAsyncBufIfSupported<double, int32_t>(q, size);
    auto d_values = alpaka::allocAsyncBufIfSupported<double, int32_t>(q, size);
    bufs.d_valuesDistributionPrefixWeights.push_back(d_prefixWeights);
    bufs.d_valuesDistributionValues.push_back(d_values);
    alpaka::memcpy(q, d_prefixWeights, alpaka::createView(devHost, prefixWeights, size));
    alpaka::memcpy(q, d_values, alpaka::createView(devHost, dist.values, size));

    return ValuesDistribution{
        .prefixWeights = alpaka::getPtrNative(d_prefixWeights),
        .energies      = alpaka::getPtrNative(d_values),
        .weightSum     = prefixWeights.back(),
        .size          = size,
    };
}

template <typename R, typename Queue, typename Acc, typename T>
R distributionToDevice(Queue& q, Bufs<Acc>& bufs, const T& distribution) {
    return distribution;
}

template <typename Queue, typename Acc>
Distribution distributionToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::Distribution& dist) {
    return std::visit([&](const auto& d) { return distributionToDevice<Distribution>(q, bufs, d); }, dist);
}

template <typename Queue, typename Acc>
ProductDistribution distributionToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::ProductDistribution& dist) {
    return std::visit([&](const auto& d) { return distributionToDevice<ProductDistribution>(q, bufs, d); }, dist);
}

template <typename Queue, typename Acc>
Source sourceToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::PointSource& source) {
    return PointSource{
        .numRays = source.numRays,
        .rayOffset = source.rayOffset,
        .rayOrigin = {
            distributionToDevice<Distribution>(q, bufs, source.rayOrigin[0]),
            distributionToDevice(q, bufs, source.rayOrigin[1]),
            distributionToDevice(q, bufs, source.rayOrigin[2]),
        },
        .rayAngle = {
            distributionToDevice(q, bufs, source.rayAngle[0]),
            distributionToDevice(q, bufs, source.rayAngle[1]),
        },
        .rayEnergy = distributionToDevice(q, bufs, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Queue, typename Acc>
Source sourceToDevice(Queue& q, Bufs<Acc>& bufs, const rayx::ProductSource& source) {
    return ProductSource{
        .numRaysPerCombination = source.numRaysPerCombination,
        .rayOffset = source.rayOffset,
        .rayOrigin = {
            distributionToDevice<ProductDistribution>(q, bufs, source.rayOrigin[0]),
            distributionToDevice(q, bufs, source.rayOrigin[1]),
            distributionToDevice(q, bufs, source.rayOrigin[2]),
        },
        .rayAngle = {
            distributionToDevice(q, bufs, source.rayAngle[0]),
            distributionToDevice(q, bufs, source.rayAngle[1]),
        },
        .rayEnergy = distributionToDevice(q, bufs, source.rayEnergy),
        .polarization = source.polarization,
    };
}

template <typename Queue, typename Acc, typename T>
Source sourceToDevice(Queue& q, Bufs<Acc>& bufs, const T& source) {
    return source;
}

template <typename Queue, typename Acc>
BeamlineResources<Acc> beamlineToDevice(Queue& q, const rayx::Beamline& beamline) {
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



    // TODO: element is now a variant. we need to unwrap SurfaceElement
    auto toElement = [](const Object& object) -> rayx::Element {
        return std::get<rayx::Element>(object);
    };

    auto beamlineElements = std::views::all(beamline.objects)
        | std::views::filter(isElement)
        | std::views::transform(toElement);

    auto toElementGeometry = [](const rayx::Element& element) -> ElementGeometry {
        return ElementGeometry{
            .area = element.area,
            .curvature = element.curvature,
            .slopeError = element.slopeError,
        };
    };

    auto toElementBehavior = [&q, &bufs](const rayx::Element& element) -> Behavior {
        return std::visit([&](const auto& behavior) { return behaviorToDevice(q, bufs, behavior); }, element.behavior);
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



    auto toSource = [](const Object& object) -> rayx::Source {
        return std::get<rayx::Source>(object);
    };

    auto beamlineSources = std::views::all(beamline.objects)
        | std::views::filter(isSource)
        | std::views::transform(toSource);

    auto toSource2 = [&q, &bufs](const rayx::Source& source) -> Source {
        return std::visit([&](const auto& src) { return sourceToDevice(q, bufs, src); }, source);
    };

    auto h_beamlineSources = beamlineSources | std::views::transform(toSource2) | std::ranges::to<std::vector>();
    auto d_source = alpaka::allocAsyncBufIfSupported<Source, int32_t>(q, h_beamlineSources.size());
    alpaka::memcpy(q, d_sources, alpaka::createView(devHost, h_beamlineSources, h_beamlineSources.size()));



    return BeamlineResources {
        .transforms = d_transforms,
        .numObjects = static_cast<int>(beamline.objects.size()),
        .elementGeometries = d_elementGeometries,
        .elementBehaviors = d_elementBehaviors,
        .elementObjectIds = d_elementObjectIds,
        .numElements = static_cast<int>(h_elementGeometries.size()),
        .sources = d_sources,
        .sourceObjectIds = d_sourceObjectIds,
        .numSources = static_cast<int>(h_beamlineSources.size()),
        .coatingLayers = bufs.coatings,
    };
}

}
