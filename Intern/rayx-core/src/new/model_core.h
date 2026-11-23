#pragma once

/*
 *  rules:
 *  - alias ir until it diverges
 */

#include <alpaka/alpaka.hpp>
#include <array>
#include <complex>
#include <cstdint>
#include <type_traits>
#include <variant>
#include <vector>

#include "model_ir.h"

namespace rayx::detail::core {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using Area            = ir::Area;
using LimitedArea     = ir::LimitedArea;
using DiffractiveArea = ir::DiffractiveArea;

using FlatCurvature    = ir::FlatCurvature;
using QuadricCurvature = ir::QuadricCurvature;
using ToroidCurvature  = ir::ToroidCurvature;
using CubicCurvature   = ir::CubicCurvature;
using Curvature        = ir::Curvature;

using SlopeError = ir::SlopeError;

using CoatingLayer = ir::CoatingLayer;

/// points into one of Bufs::coatings
struct Coating {
    CoatingLayer* layers;
    int numLayers;
};

using DetectorBehavior = ir::DetectorBehavior;
using ApertureBehavior = ir::ApertureBehavior;
using SlitBehavior     = ir::SlitBehavior;

struct FoilBehavior {
    double substrateThickness;
    double substrateRoughness;
    Coating coating;
    int substrate;
};

struct MirrorBehavior {
    int substrate;
    Coating coating;
};

using GratingBehavior = ir::GratingBehavior;
using RzpBehavior     = ir::RzpBehavior;
using CrystalBehavior = ir::CrystalBehavior;

using Behavior =
    std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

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

using UniformDistribution  = ir::UniformDistribution;
using GaussianDistribution = ir::GaussianDistribution;

/// points into one of Bufs::distributionPrefixWeights and one of Bufs::distributionValues
struct ValuesDistribution {
    double* prefixWeights;
    double* values;
    double weightSum;
    int size;
};

using Distribution        = std::variant<double, UniformDistribution, GaussianDistribution, ValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

struct PointSource {
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution photonEnergy;
    common::LocalElectricField polarization;
};

struct ProductSource {
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution photonEnergy;
    common::LocalElectricField polarization;
};

using UndulatorSigmaType = rayx::detail::ir::UndulatorSigmaType;

struct SimpleUndulatorSource {
    UndulatorSigmaType undulatorSigmaType;
    double undulatorLength;
    double electronSigmaX;
    double electronSigmaXs;
    double electronSigmaY;
    double electronSigmaYs;
    double depth;
    double photonEnergy;
    common::LocalElectricField polarization;
};

using ElectronEnergyOrientation = rayx::detail::ir::ElectronEnergyOrientation;

struct DipoleSource {
    double bendingRadius;
    ElectronEnergyOrientation electronEnergyOrientation;
    double width;
    double height;
    double electronEnergy;
    double criticalEnergy;
    double photonEnergy;
    double verticalElectronBeamDivergence;
    double energySpread;
    double horizontalDivergence;
};

using SimpleUndulatorSource = ir::SimpleUndulatorSource;
using DipoleSource          = ir::DipoleSource;

using Source = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

/**
 *  all baked materials, concatenated. points into Bufs::material*.
 *  material m (the index used by CoatingLayer::material and the substrates) covers the entries [offsets[m], offsets[m + 1]).
 *  the energies of one material are sorted in ascending order.
 */
struct MaterialTable {
    const int32_t* offsets;  // numMaterials + 1 entries
    const double* energies;
    const std::complex<double>* refractiveIndices;  // same size as energies
    int numMaterials;
};

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

struct Transform {
    glm::dmat4 in;
    glm::dmat4 out;
};

// these are copied to the device with a plain memcpy, so they must be trivially copyable.
// it also makes growing the host vectors cheap while they are collected.
static_assert(std::is_trivially_copyable_v<Transform>);
static_assert(std::is_trivially_copyable_v<SurfaceElementGeometry>);
static_assert(std::is_trivially_copyable_v<Behavior>);
static_assert(std::is_trivially_copyable_v<Source>);
static_assert(std::is_trivially_copyable_v<CoatingLayer>);
static_assert(std::is_trivially_copyable_v<MaterialTable>);
static_assert(std::is_trivially_copyable_v<std::complex<double>>);

template <typename Acc, typename T>
using Buf = alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>;

// TODO: reorganize Beamline and TraceParams to fit how tracing actually uses it.
template <typename Acc>
struct TraceParams {
    uint64_t seed;
    bool sequential;
    int maxEvents;
    common::RayAttrMask attrRecordMask;
    int maxBatchSize;

    Buf<Acc, Transform> transforms;
    Buf<Acc, bool> objectRecordMask;
    int numObjects;

    Buf<Acc, SurfaceElementGeometry> surfaceElementGeometries;
    Buf<Acc, Behavior> surfaceElementBehaviors;
    Buf<Acc, int> surfaceElementObjectIds;
    int numSurfaceElements;

    Buf<Acc, Source> sources;
    Buf<Acc, int> sourceObjectIds;
    std::vector<int> sourceNumRays;
    int numSources;

    MaterialTable materials;

    // additional resources for materials, coatings and distributions
    std::vector<Buf<Acc, CoatingLayer>> coatings;             // one per coating
    std::vector<Buf<Acc, double>> distributionPrefixWeights;  // one per ValuesDistribution
    std::vector<Buf<Acc, double>> distributionValues;         // one per ValuesDistribution
    Buf<Acc, int32_t> materialOffsets;
    Buf<Acc, double> materialEnergies;
    Buf<Acc, std::complex<double>> materialRefractiveIndices;
};

}  // namespace rayx::detail::core
