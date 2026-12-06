/**
 *  @file
 *  @brief Lowered, intermediate representation of the model, used by both api and core.
 *
 *  since, this model is not meant to be mutated by a user, it is allowed to be:
 *  - verbose
 *  - redundant
 */

#pragma once

#include <algorithm>
#include <array>
#include <complex>
#include <cstdint>
#include <glm.hpp>
#include <optional>
#include <variant>
#include <vector>

#include "rayx/ElectricField.h"
#include "rayx/Material/ScatteringFactorDatabase.h"
#include "rayx/Misc.h"

namespace rayx::detail::model_ir {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

struct UnlimitedArea {};

struct RectArea {
    double width;
    double height;
};

struct EllipseArea {
    double horizontalDiameter;
    double verticalDiameter;
};

struct TrapezoidArea {
    double topWidth;
    double bottomWidth;
    double height;
};

using Area            = std::variant<UnlimitedArea, RectArea, EllipseArea, TrapezoidArea>;
using LimitedArea     = std::variant<RectArea, EllipseArea, TrapezoidArea>;
using DiffractiveArea = std::variant<RectArea, EllipseArea>;

struct FlatCurvature {};

struct QuadricCurvature {
    int icurv;
    double a11;
    double a12;
    double a13;
    double a14;
    double a22;
    double a23;
    double a24;
    double a33;
    double a34;
    double a44;
};

enum class ToroidType {
    Convex,
    Concave,
};

struct ToroidCurvature {
    double longRadius;
    double shortRadius;
    ToroidType toroidType;
};

struct CubicCurvature {
    double a11;
    double a12;
    double a13;
    double a14;
    double a22;
    double a23;
    double a24;
    double a33;
    double a34;
    double a44;

    double b12;
    double b13;
    double b21;
    double b23;
    double b31;
    double b32;

    double psi;
};

using Curvature = std::variant<FlatCurvature, QuadricCurvature, ToroidCurvature, CubicCurvature>;

struct SlopeError {
    double saggitalRms;
    double meridionalRms;
};

struct CoatingLayer {
    double thickness;  ///< [nm], unlike other lengths
    double roughness;  ///< [nm], unlike other lengths
    int material;
};

using Coating = std::vector<CoatingLayer>;

struct DetectorBehavior {};

struct ApertureBehavior {
    LimitedArea apertureArea;
};

struct SlitBehavior {
    DiffractiveArea slitArea;                     ///< the opening; a ray outside it is absorbed
    std::optional<DiffractiveArea> beamstopArea;  ///< a stop inside the opening; a ray inside it is absorbed. nullopt for none
};

struct FoilBehavior {
    int substrate;
    double substrateThickness;  ///< [nm], unlike other lengths
    double substrateRoughness;  ///< [nm], unlike other lengths
    Coating coating;
};

struct MirrorBehavior {
    int substrate;
    Coating coating;
};

struct GratingBehavior {
    int orderOfDiffraction;
    double lineDensity;
    std::array<double, 6> vls;
};

struct RzpBehavior {
    int imageType;
    int rzpType;
    int derivationMethod;
    int designOrderOfDiffraction;
    int orderOfDiffraction;
    int additionalOrder;
    double designWavelength;
    double fresnelZOffset;
    double designSagittalEntranceArmLength;
    double designSagittalExitArmLength;
    double designMeridionalEntranceArmLength;
    double designMeridionalExitArmLength;
    double designAlphaAngle;
    double designBetaAngle;
};

struct CrystalBehavior {
    double dSpacing2;
    double unitCellVolume;
    double offsetAngle;
    double structureFactorReF0;
    double structureFactorImF0;
    double structureFactorReFH;
    double structureFactorImFH;
    double structureFactorReFHC;
    double structureFactorImFHC;
};

using Behavior =
    std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

struct SurfaceElement {
    glm::dmat4 globalTransform;
    Area area;
    Curvature curvature;
    SlopeError slopeError;
    Behavior behavior;
};

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

struct UniformDistribution {
    double center;
    double width;
};

struct GaussianDistribution {
    double mean;
    double standardDeviation;
};

struct WeightedValuesDistribution {
    struct Weights {
        std::vector<double> values;  // one weight per value of the distribution, so the same size
        /**
         *  false: only the values themselves are drawn, each with probability proportional to its weight.
         *  true: the weights are samples of a density at the values, which is linear in between, and any value from the
         *  first to the last can be drawn. The values must then be sorted ascending.
         */
        bool smooth;
    };

    std::vector<double> values;
    std::optional<Weights> weights;  // nullopt: all values weigh the same
};

/**
 *  numSamples values evenly spaced from `from` to `to`, both included: the first value is exactly from, the last
 *  exactly to, and value i between them is from + i (to - from) / (numSamples - 1) up to round-off, with i the index
 *  of the product source's dimension `dimension`. With numSamples == 1 the only value is from.
 */
struct LinSpaceDistribution {
    double from;
    double to;
    int numSamples;
    int dimension;
};

/// the values in the order they are listed, indexed by the product source's dimension `dimension`
struct ValuesDistribution {
    std::vector<double> values;
    int dimension;
};

using Distribution        = std::variant<double, UniformDistribution, GaussianDistribution, WeightedValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution, LinSpaceDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    double originShiftAlongDirection;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    LocalElectricField polarization;
};

/**
 *  A product source with its dimensions resolved, see model_api::ProductSource for their meaning: every distribution
 *  that is not a fixed value names its dimension, and dimensionSizes holds the number of values of each dimension, in
 *  the order the ray index is split over them, the first varying fastest. numRays is numRaysPerCombination times all
 *  of dimensionSizes.
 */
struct ProductSource {
    glm::dmat4 globalTransform;

    int numRaysPerCombination;
    double originShiftAlongDirection;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    LocalElectricField polarization;

    std::vector<int> dimensionSizes;
    int numRays;
};

enum class UndulatorSigmaType { Standard, Accurate };

struct SimpleUndulatorSource {
    glm::dmat4 globalTransform;

    int numRays;
    UndulatorSigmaType undulatorSigmaType;
    double undulatorLength;
    double electronSigmaX;
    double electronSigmaXs;
    double electronSigmaY;
    double electronSigmaYs;
    double depth;
    double photonEnergy;
    LocalElectricField polarization;
};

enum class ElectronEnergyOrientation { Clockwise, Counterclockwise };

struct DipoleSource {
    glm::dmat4 globalTransform;

    int numRays;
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

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

struct BakedMaterialSet {
    std::vector<MaterialRefractiveIndices> entries;
};

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

using Element = std::variant<SurfaceElement>;
using Source  = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;
using Object  = variant_cat_t<Element, Source>;

template <typename T>
constexpr bool isElement() {
    return variant_contains_v<T, Element>;
}

template <typename T>
constexpr bool isSource() {
    return variant_contains_v<T, Source>;
}

constexpr bool isElement(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isElement<std::decay_t<T>>(); }, object);
}

constexpr bool isSurfaceElement(const Element& element) { return std::holds_alternative<SurfaceElement>(element); }

constexpr bool isSurfaceElement(const Object& object) { return std::holds_alternative<SurfaceElement>(object); }

constexpr bool isSource(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isSource<std::decay_t<T>>(); }, object);
}

struct Beamline {
    std::vector<Object> objects;
    BakedMaterialSet bakedMaterialSet;
};

}  // namespace rayx::detail::model_ir
