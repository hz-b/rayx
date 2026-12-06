/**
 *  @file
 *  @brief The model as a user of rayx writes it.
 *
 *  rules:
 *  - alias ir until it diverges
 */

#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <glm.hpp>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include "rayx/Material/Material.h"

// TODO: decide wether we want to ship ir to the user or not. right now we do ship it
// if we dont want to, then we have to define common enums in common.h and use no aliases here
#include "rayx/Model/model_ir.h"

namespace rayx::detail {

inline bool isFixed(const model_ir::Distribution& dist) {
    return std::visit(overload{
                          [](double) { return true; },
                          [](const model_ir::UniformDistribution& d) { return d.width == 0; },
                          [](const model_ir::GaussianDistribution& d) { return d.standardDeviation == 0; },
                          [](const model_ir::ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                          [](const model_ir::WeightedValuesDistribution& d) {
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

namespace rayx::model_api {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using UnlimitedArea = rayx::detail::model_ir::UnlimitedArea;
using RectArea      = rayx::detail::model_ir::RectArea;
using EllipseArea   = rayx::detail::model_ir::EllipseArea;
using TrapezoidArea = rayx::detail::model_ir::TrapezoidArea;

using Area            = rayx::detail::model_ir::Area;
using LimitedArea     = rayx::detail::model_ir::LimitedArea;
using DiffractiveArea = rayx::detail::model_ir::DiffractiveArea;

using ToroidType       = rayx::detail::model_ir::ToroidType;
using FlatCurvature    = rayx::detail::model_ir::FlatCurvature;
using QuadricCurvature = rayx::detail::model_ir::QuadricCurvature;
using ToroidCurvature  = rayx::detail::model_ir::ToroidCurvature;
using CubicCurvature   = rayx::detail::model_ir::CubicCurvature;

struct SphereCurvature {
    double radius;
};

// TODO: rework curvature api. the structs dont seem to be intuitive

enum class FigureRotation { Yes, Plane, A11 };

struct EllipsoidCurvature {
    double entranceArmLength;
    double exitArmLength;
    double shortHalfAxisB;
    double longHalfAxisA;
    double designGrazingIncidenceAngle;
    FigureRotation figureRotation;
    double parameterA11;
};

struct ParaboloidCurvature {
    double armLength;
    double parameterP;
    double parameterPType;
    double grazingIncAngle;
    double parameterA11;
};

struct ConeCurvature {
    double incidenceAngle;
    double entranceArmLength;
    double exitArmLength;
    double totalLength;
};

enum class CylinderDirection {
    LongRadiusR,
    ShortRadiusRho,
};

struct CylinderCurvature {
    CylinderDirection direction;
    double radius;
    double incidenceAngle;
    double entranceArmLength;
    double exitArmLength;
};

using Curvature = std::variant<FlatCurvature, SphereCurvature, EllipsoidCurvature, ParaboloidCurvature, ConeCurvature, CylinderCurvature,
                               QuadricCurvature, ToroidCurvature, CubicCurvature>;

using SlopeError = rayx::detail::model_ir::SlopeError;

struct CoatingLayer {
    Material material;
    double thickness;  ///< [nm], unlike other lengths
    double roughness;  ///< [nm], unlike other lengths
};

using Coating = std::vector<CoatingLayer>;

using DetectorBehavior = rayx::detail::model_ir::DetectorBehavior;
using ApertureBehavior = rayx::detail::model_ir::ApertureBehavior;
using SlitBehavior     = rayx::detail::model_ir::SlitBehavior;
using GratingBehavior  = rayx::detail::model_ir::GratingBehavior;
using RzpBehavior      = rayx::detail::model_ir::RzpBehavior;
using CrystalBehavior  = rayx::detail::model_ir::CrystalBehavior;

struct FoilBehavior {
    Material substrate;
    double substrateThickness;  ///< [nm], unlike other lengths
    double substrateRoughness;  ///< [nm], unlike other lengths
    Coating coating;
};

struct MirrorBehavior {
    Material substrate;
    Coating coating;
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

using UniformDistribution        = rayx::detail::model_ir::UniformDistribution;
using GaussianDistribution       = rayx::detail::model_ir::GaussianDistribution;
using ValuesDistribution         = rayx::detail::model_ir::ValuesDistribution;
using WeightedValuesDistribution = rayx::detail::model_ir::WeightedValuesDistribution;
using Distribution               = rayx::detail::model_ir::Distribution;
using ProductDistribution        = rayx::detail::model_ir::ProductDistribution;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

/**
 *  randomly sampled source.
 *  ray attributes are independently sampled from the specified distributions.
 *  can create coherent plane or spherical waves.
 */
struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    /**
     *  moves each ray's start along its own direction [mm], once origin and direction are drawn. A negative shift starts
     *  the rays before their origin, so that rays of different directions all pass through it, at the same optical path
     *  length: a sweep of incidence angles onto one spot of a mirror, or a beam converging onto a sample.
     */
    double originShiftAlongDirection;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    LocalElectricField polarization;

    bool isCoherent() const { return rayx::detail::isCoherent(rayOrigin, rayAngle, rayEnergy); }
};

/**
 *  product sampled source.
 *  rays are generated for each combination of values from the specified distributions.
 *  the number of rays per combination is specified by numRaysPerCombination.
 *  can create coherent plane or spherical waves.
 */
struct ProductSource {
    glm::dmat4 globalTransform;

    int numRaysPerCombination;
    /**
     *  moves each ray's start along its own direction [mm], once origin and direction are drawn. A negative shift starts
     *  the rays before their origin, so that rays of different directions all pass through it, at the same optical path
     *  length: a sweep of incidence angles onto one spot of a mirror, or a beam converging onto a sample.
     */
    double originShiftAlongDirection;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    LocalElectricField polarization;

    int numRays() const {
        auto count = [](const ProductDistribution& dist) -> int {
            return std::visit(rayx::detail::overload{
                                  [&](const double&) { return 1; },
                                  [&](const ValuesDistribution& d) { return static_cast<int>(d.values.size()); },
                              },
                              dist);
        };

        int n = numRaysPerCombination;
        for (const auto& dist : rayOrigin) n *= count(dist);
        for (const auto& dist : rayAngle) n *= count(dist);
        n *= count(rayEnergy);
        return n;
    }

    bool isCoherent() const { return rayx::detail::isCoherent(rayOrigin, rayAngle, rayEnergy); }
};

using UndulatorSigmaType    = rayx::detail::model_ir::UndulatorSigmaType;
using SimpleUndulatorSource = rayx::detail::model_ir::SimpleUndulatorSource;

using ElectronEnergyOrientation = rayx::detail::model_ir::ElectronEnergyOrientation;
using DipoleSource              = rayx::detail::model_ir::DipoleSource;

// TODO:
// struct FieldSource {
// };

// TODO: maybe we dont want to support this, yet
// struct InputSource {
//     glm::dmat4 globalTransform;
//
//     Rays rays;
//     std::optional<Distribution3> rayOrigin;
//     std::optional<Distribution3> rayAangle;
//     std::optional<Distribution> photonEnergy;
//     std::optional<LocalElectricField> polarization;
// };

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

using Element = std::variant<SurfaceElement>;
using Source  = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;
using Object  = rayx::detail::variant_cat_t<Element, Source>;

template <typename T>
constexpr bool isElement() {
    return rayx::detail::variant_contains_v<T, Element>;
}

template <typename T>
constexpr bool isSource() {
    return rayx::detail::variant_contains_v<T, Source>;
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

}  // namespace rayx::model_api
