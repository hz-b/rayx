/**
 *  @file
 *  @brief The model as the device sees it.
 *
 *  rules:
 *  - alias ir until it diverges
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <array>
#include <cstdint>
#include <type_traits>
#include <variant>
#include <vector>

#include "rayx/Model/model_ir.h"
#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/Complex.h"

namespace rayx::detail::model_core {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using UnlimitedArea   = model_ir::UnlimitedArea;
using RectArea        = model_ir::RectArea;
using EllipseArea     = model_ir::EllipseArea;
using TrapezoidArea   = model_ir::TrapezoidArea;
using Area            = model_ir::Area;
using LimitedArea     = model_ir::LimitedArea;
using DiffractiveArea = model_ir::DiffractiveArea;

using FlatCurvature    = model_ir::FlatCurvature;
using QuadricCurvature = model_ir::QuadricCurvature;
using ToroidType       = model_ir::ToroidType;
using ToroidCurvature  = model_ir::ToroidCurvature;
using CubicCurvature   = model_ir::CubicCurvature;
using Curvature        = model_ir::Curvature;

using SlopeError = model_ir::SlopeError;

using CoatingLayer = model_ir::CoatingLayer;

/// points into one of Bufs::coatings
struct Coating {
    CoatingLayer* layers;
    int numLayers;
};

using DetectorBehavior = model_ir::DetectorBehavior;
using ApertureBehavior = model_ir::ApertureBehavior;

struct SlitBehavior {
    DiffractiveArea slitArea;
    DiffractiveArea beamstopArea;
    bool hasBeamstop;
};

struct FoilBehavior {
    double substrateThickness;
    Coating coating;
    int substrate;
};

struct MirrorBehavior {
    int substrate;
    Coating coating;
};

using GratingBehavior = model_ir::GratingBehavior;
using RzpBehavior     = model_ir::RzpBehavior;
using CrystalBehavior = model_ir::CrystalBehavior;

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

using UniformDistribution  = model_ir::UniformDistribution;
using GaussianDistribution = model_ir::GaussianDistribution;

/**
 *  points into one of TraceParams::distributionValues, and when weighted into one of TraceParams::distributionPrefixWeights,
 *  and when smooth into one of TraceParams::distributionWeights.
 *
 *  Not weighted: prefixWeights is nullptr, and every value is equally likely.
 *  Not smooth: prefixWeights has one entry per value, the running sum of the weights.
 *  Smooth: the density is linear between neighbouring values, so prefixWeights has one entry per segment between two
 *  neighbours, the running sum of the segments' areas, and weights holds the density at each value.
 */
struct WeightedValuesDistribution {
    double* prefixWeights;  ///< nullptr when not weighted
    double* values;
    double* weights;  ///< only when smooth, nullptr otherwise
    double weightSum;
    int size;  ///< the number of values
    bool smooth;
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, WeightedValuesDistribution>;

/**
 *  the values of a product source's distribution, one per index; points into one of TraceParams::distributionValues.
 *
 *  A ray's index within the source is a number whose digits are the dimensions' indices, the first dimension varying
 *  fastest. This distribution's index is its dimension's digit, (sourceRayIndex / stride) % size, with stride the
 *  product of the sizes of all earlier dimensions. Coupled distributions share their stride and size, and so their index.
 */
struct ValuesDistribution {
    double* values;
    int stride;
    int size;  ///< the number of values
};

/**
 *  numSamples values evenly spaced: value i is from + i step, except the last (i == numSamples - 1), which is to; with
 *  numSamples == 1 to equals from. The index as for ValuesDistribution, with numSamples as size.
 */
struct LinSpaceDistribution {
    double from;
    double step;
    double to;
    int numSamples;
    int stride;
};

using ProductDistribution = std::variant<double, ValuesDistribution, LinSpaceDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

struct PointSource {
    double originShiftAlongDirection;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    LocalElectricField polarization;
};

struct ProductSource {
    double originShiftAlongDirection;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    LocalElectricField polarization;
};

using UndulatorSigmaType = rayx::detail::model_ir::UndulatorSigmaType;

/// the sizes are derived on the host, from the electron beam and the undulator's own radiation
struct SimpleUndulatorSource {
    double width;                 ///< sigma of the gaussian position, horizontal [mm]
    double height;                ///< sigma of the gaussian position, vertical [mm]
    double depth;                 ///< extent of the uniform position along the beam [mm]
    double horizontalDivergence;  ///< sigma of the gaussian horizontal angle [rad]
    double verticalDivergence;    ///< sigma of the gaussian vertical angle [rad]
    double photonEnergy;          ///< [eV]
    LocalElectricField polarization;
};

using ElectronEnergyOrientation = rayx::detail::model_ir::ElectronEnergyOrientation;

/// the parameters as the model gives them, plus what is derived from them on the host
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

    // derived
    double gamma;               ///< the electrons' Lorentz factor
    double verticalDivergence;  ///< of the radiation, including the electron beam
    double maxFlux;             ///< the largest flux within the energy spread, which energy sampling rejects against
    double maxIntensity;        ///< the largest intensity over the vertical angle, which angle sampling rejects against
};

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
    const rayx::detail::complex::Complex* refractiveIndices;  // same size as energies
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
static_assert(std::is_trivially_copyable_v<rayx::detail::complex::Complex>);

template <typename Acc, typename T>
using Buf = alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>;

template <typename Acc>
struct TraceParams {
    uint64_t seed;
    bool sequential;
    int maxEvents;
    RayAttrMask attrRecordMask;
    int maxBatchSize;

    Buf<Acc, Transform> transforms;
    Buf<Acc, bool> objectRecordMask;
    int numObjects;

    Buf<Acc, SurfaceElementGeometry> surfaceElementGeometries;
    Buf<Acc, Behavior> surfaceElementBehaviors;
    Buf<Acc, int> surfaceElementObjectIds;
    int numSurfaceElements;

    Buf<Acc, Source> sources;
    // host side: only read when cutting the trace into batches, see Pipeline/Batch.h
    std::vector<int> sourceObjectIds;
    std::vector<int> sourceNumRays;
    int numSources;

    MaterialTable materials;

    // additional resources for materials, coatings and distributions
    std::vector<Buf<Acc, CoatingLayer>> coatings;             // one per coating
    std::vector<Buf<Acc, double>> distributionPrefixWeights;  // one per weighted WeightedValuesDistribution
    std::vector<Buf<Acc, double>> distributionWeights;        // one per smooth WeightedValuesDistribution
    std::vector<Buf<Acc, double>> distributionValues;         // one per ValuesDistribution and WeightedValuesDistribution
    Buf<Acc, int32_t> materialOffsets;
    Buf<Acc, double> materialEnergies;
    Buf<Acc, rayx::detail::complex::Complex> materialRefractiveIndices;
};

}  // namespace rayx::detail::model_core
