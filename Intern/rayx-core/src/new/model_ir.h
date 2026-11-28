#pragma once

#include <algorithm>
#include <array>
#include <complex>
#include <cstdint>
#include <glm.hpp>
#include <optional>
#include <variant>
#include <vector>

#include "model_common.h"
#include "model_misc.h"

/**
 *  lowered, intermediate representation of the model, used by both api and core.
 */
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
    double thickness;
    double roughness;
    int material;
};

using Coating = std::vector<CoatingLayer>;

struct DetectorBehavior {};

struct ApertureBehavior {
    LimitedArea apertureArea;
};

struct SlitBehavior {
    DiffractiveArea slitArea;
};

struct FoilBehavior {
    int substrate;
    double substrateThickness;
    double substrateRoughness;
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
    std::optional<double> clipping;  // if provided, the distribution is truncated at mean +/- clipping * standardDeviation
};

struct ValuesDistribution {
    std::vector<double> values;
    std::optional<std::vector<double>> weights;  // if provided, must have same size as values.
    // bool smooth; // TODO: makes sense for Distribution but not for ProductDistribution.
};

using Distribution        = std::variant<double, UniformDistribution, GaussianDistribution, ValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    common::LocalElectricField polarization;
};

struct ProductSource {
    glm::dmat4 globalTransform;

    int numRaysPerCombination;
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    common::LocalElectricField polarization;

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
    common::LocalElectricField polarization;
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
};

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

using MaterialSetEntry = common::MaterialSetEntry;

struct BakedMaterialSet {
    std::vector<MaterialSetEntry> entries;
};

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

struct TraceModeSequential {};  // requires one source at `beamline objects index = 0` and no other sources
struct TraceModeNonSequential {
    std::optional<int> maxEvents;
};
using TraceMode = std::variant<TraceModeSequential, TraceModeNonSequential>;

struct TraceParams {
    uint64_t seed;
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;
    common::RayAttrMask attrRecordMask;
    std::optional<int> maxBatchSize;
    BakedMaterialSet bakedMaterialSet;
    Beamline beamline;
};

}  // namespace rayx::detail::model_ir

namespace rayx::detail {

inline bool isFixed(const model_ir::Distribution& dist) {
    return std::visit(overload{
                          [](double) { return true; },
                          [](const model_ir::UniformDistribution& d) { return d.width == 0; },
                          [](const model_ir::GaussianDistribution& d) { return d.standardDeviation == 0; },
                          [](const model_ir::ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

inline bool isFixed(const model_ir::ProductDistribution& dist) {
    return std::visit(overload{
                          [](double) { return true; },
                          [](const model_ir::ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

template <typename D>
inline bool isCoherent(const std::array<D, 3>& origin, const std::array<D, 2>& angle, const D& energy) {
    const bool transverseOriginFixed = isFixed(origin[0]) && isFixed(origin[1]);
    const bool angleFixed            = isFixed(angle[0]) && isFixed(angle[1]);
    return (transverseOriginFixed || angleFixed) && isFixed(origin[2]) && isFixed(energy);
}

}  // namespace rayx::detail
