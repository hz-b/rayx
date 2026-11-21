#pragma once

/*
 *  rules:
 *  - alias ir until it diverges
 */

#include <array>
#include <variant>
#include <vector>

#include <alpaka/alpaka.hpp>

#include "model_ir.h"

namespace rayx::detail::core {

template <typename Acc, typename T>
using Buf = alpaka::Buf<Acc, T, alpaka::Dim<1>, int32_t>;

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using Area = ir::Area;
using LimitedArea = ir::LimitedArea;
using DiffractiveArea = ir::DiffractiveArea;

using FlatCurvature = ir::FlatCurvature;
using QuadricCurvature = ir::QuadricCurvature;
using ToroidCurvature = ir::ToroidCurvature;
using CubicCurvature = ir::CubicCurvature;
using Curvature = ir::Curvature;

using SlopeError = ir::SlopeError;

using Material = ir::Material;

using CoatingLayer = ir::CoatingLayer;

struct Coating {
    CoatingLayer* layers;
    int numLayers;
};

using DetectorBehavior = ir::DetectorBehavior;
using ApertureBehavior = ir::ApertureBehavior;
using SlitBehavior = ir::SlitBehavior;

struct FoilBehavior {
    double substrateThickness;
    double substrateRoughness;
    Coating coating;
    int substrate;
};

struct MirrorBehavior {
    Material substrate;
    Coating coating;
};

using GratingBehavior = ir::GratingBehavior;
using RzpBehavior = ir::RzpBehavior;
using CrystalBehavior = ir::CrystalBehavior;

using Behavior = std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

struct SurfaceElementGeometry {
    Area area;
    Curvature curvature;
    SlopeError slopeError;
};

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

using UniformDistribution = ir::UniformDistribution;
using GaussianDistribution = ir::GaussianDistribution;

struct ValuesDistribution {
    double* prefixWeights;
    double* values;
    double weightSum;
    int size;
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, ValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

struct PointSource {
    int numRays;
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution photonEnergy;
    common::LocalElectricField polarization;
};

struct ProductSource {
    int numRaysPerCombination;
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution photonEnergy;
    common::LocalElectricField polarization;
};

using SimpleUndulatorSource = ir::SimpleUndulatorSource;
using DipoleSource = ir::DipoleSource;

using Source = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

struct Transform {
    glm::dmat4 in;
    glm::dmat4 out;
};

template <typename Acc>
struct Bufs {
    std::vector<Buf<Acc, CoatingLayer>> coatings;
    std::vector<Buf<Acc, double>> valuesDistributionPrefixWeights;
    std::vector<Buf<Acc, double>> valuesDistributionValues;
};

template <typename Acc>
struct Beamline {
    Buf<Acc, Transform> transforms;
    int numObjects;

    Buf<Acc, SurfaceElementGeometry> surfaceElementGeometries;
    Buf<Acc, Behavior> surfaceElementBehaviors;
    Buf<Acc, int> surfaceElementObjectIds;
    int numSurfaceElements;

    Buf<Acc, Source> sources;
    Buf<Acc, int> sourceObjectIds;
    int numSources;

    // TODO
    // Buf<Acc, int32_t> materialIndices;
    // Buf<Acc, double> materialTable;

    Bufs<Acc> bufs;
};

}
