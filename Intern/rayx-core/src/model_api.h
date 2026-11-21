#pragma once

/*
 * rules:
 * - alias ir until it diverges
 */

#include <array>
#include <complex>
#include <cstdint>
#include <glm.hpp>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <type_traits>

#include "model_ir.h"

namespace rayx::api {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using UnlimitedArea = detail::ir::UnlimitedArea;
using RectArea = detail::ir::RectArea;
using EllipseArea = detail::ir::EllipseArea;
using TrapezoidArea = detail::ir::TrapezoidArea;

using Area            = detail::ir::Area;
using LimitedArea     = detail::ir::LimitedArea;
using DiffractiveArea = detail::ir::DiffractiveArea;

using ToroidType = detail::ir::ToroidType;
using FlatCurvature = detail::ir::FlatCurvature;
using QuadricCurvature = detail::ir::QuadricCurvature;
using ToroidCurvature = detail::ir::ToroidCurvature;
using CubicCurvature = detail::ir::CubicCurvature;

struct SphereCurvature {
    double radius;
};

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

using Curvature = std::variant<FlatCurvature, SphereCurvature, EllipsoidCurvature, ParaboloidCurvature, ConeCurvature, CylinderCurvature, QuadricCurvature, ToroidCurvature, CubicCurvature>;

using SlopeError = detail::ir::SlopeError;

using Material = std::string;

struct CoatingLayer {
    Material material;
    double thickness;
    double roughness;
};

using Coating = std::vector<CoatingLayer>;

using DetectorBehavior = detail::ir::DetectorBehavior;
using ApertureBehavior = detail::ir::ApertureBehavior;
using SlitBehavior = detail::ir::SlitBehavior;
using GratingBehavior = detail::ir::GratingBehavior;
using RzpBehavior = detail::ir::RzpBehavior;
using CrystalBehavior = detail::ir::CrystalBehavior;

struct FoilBehavior {
    Material substrate;
    double substrateThickness;
    double substrateRoughness;
    Coating coating;
};

struct MirrorBehavior {
    Material substrate;
    Coating coating;
};

using Behavior = std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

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

using UniformDistribution = detail::ir::UniformDistribution;
using GaussianDistribution = detail::ir::GaussianDistribution;
using ValuesDistribution = detail::ir::ValuesDistribution;
using Distribution = detail::ir::Distribution;
using ProductDistribution = detail::ir::ProductDistribution;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

namespace detail {

inline bool isFixed(const Distribution& dist) {
    return std::visit(misc::overload{
                          [](double) { return true; },
                          [](const UniformDistribution& d) { return d.width == 0; },
                          [](const GaussianDistribution& d) { return d.standardDeviation == 0; },
                          [](const ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

inline bool isFixed(const ProductDistribution& dist) {
    return std::visit(misc::overload{
                          [](double) { return true; },
                          [](const ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

template <typename D>
bool isCoherent(const std::array<D, 3>& origin, const std::array<D, 2>& angle, const D& energy) {
    const bool transverseOriginFixed = isFixed(origin[0]) && isFixed(origin[1]);
    const bool angleFixed            = isFixed(angle[0]) && isFixed(angle[1]);
    return (transverseOriginFixed || angleFixed) && isFixed(origin[2]) && isFixed(energy);
}

}

/**
 *  randomly sampled source.
 *  ray attributes are independently sampled from the specified distributions.
 *  can create coherent plane or spherical waves.
 */
struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    common::LocalElectricField polarization;

    bool isCoherent() const {
        return detail::isCoherent(rayOrigin, rayAngle, rayEnergy);
    }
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
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    common::LocalElectricField polarization;

    int numRays() const {
        auto count = [](const ProductDistribution& dist) -> int {
            return std::visit(misc::overload{
                [&](const double&) { return 1; },
                [&](const ValuesDistribution& d) { return static_cast<int>(d.values.size()); },
            }, dist);
        };

        int n = numRaysPerCombination;
        for (const auto& dist : rayOrigin) n *= count(dist);
        for (const auto& dist : rayAngle) n *= count(dist);
        n *= count(rayEnergy);
        return n;
    }

    bool isCoherent() const {
        return detail::isCoherent(rayOrigin, rayAngle, rayEnergy);
    }
};

using UndulatorSigmaType = detail::ir::UndulatorSigmaType;
using SimpleUndulatorSource = detail::ir::SimpleUndulatorSource;

using ElectronEnergyOrientation = detail::ir::ElectronEnergyOrientation;
using DipoleSource = detail::ir::DipoleSource;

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
using Source = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;
using Object = detail::variant_cat_t<Element, Source>;

template <typename T>
constexpr bool isElement() {
    return detail::variant_contains_v<T, Element>;
}

template <typename T>
constexpr bool isSource() {
    return detail::variant_contains_v<T, Source>;
}

constexpr bool isElement(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isElement<std::decay_t<T>>(); }, object);
}

constexpr bool isSurfaceElement(const Element& element) {
    return std::holds_alternative<SurfaceElement>(element);
}

constexpr bool isSurfaceElement(const Object& object) {
    return std::holds_alternative<SurfaceElement>(object);
}

constexpr bool isSource(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isSource<std::decay_t<T>>(); }, object);
}

struct Beamline {
    std::vector<Object> objects;
};

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

using MaterialSetEntry = detail::ir::MaterialSetEntry;

class MaterialSet {
public:
    MaterialSet(std::function<bool(std::string_view)> hasMaterial,
                std::function<std::vector<std::string>()> listMaterials,
                std::function<MaterialSetEntry(std::string_view)> getMaterial)
        : m_listMaterials(std::move(listMaterials)),
          m_hasMaterial(std::move(hasMaterial)),
          m_getMaterial(std::move(getMaterial)) {}

    MaterialSet(std::map<std::string, MaterialSetEntry> materials) {
        auto materialsRaii = std::make_shared<std::map<std::string, MaterialSetEntry>>(std::move(materials));

        m_listMaterials = [materialsRaii]() {
            std::vector<std::string> result;
            for (const auto& [name, _] : *materialsRaii) result.push_back(name);
            return result;
        };
        m_hasMaterial = [materialsRaii](std::string_view material) {
            return materialsRaii->contains(std::string(material));
        };
        m_getMaterial = [materialsRaii](std::string_view material) {
            auto it = materialsRaii->find(std::string(material));
            if (it == materialsRaii->end()) throw std::runtime_error(std::format("material not found: '{}'", material));
            return it->second;
        };
    }

    MaterialSet(const MaterialSet&) = delete;
    MaterialSet(MaterialSet&&) = default;

    MaterialSet& operator=(const MaterialSet&) = delete;
    MaterialSet& operator=(MaterialSet&&) = default;

    std::vector<std::string> listMaterials() const {
        return m_listMaterials();
    }

    bool hasMaterial(std::string_view material) const {
        auto it = m_cache.find(std::string(material));
        if (it != m_cache.end()) return true;
        else return m_hasMaterial(material);
    }

    MaterialSetEntry getMaterial(std::string_view material) const {
        auto it = m_cache.find(std::string(material));
        if (it != m_cache.end()) return it->second;
        else {
            auto entry = m_getMaterial(material);
            m_cache[std::string(material)] = entry;
            return entry;
        }
    }

private:
    std::function<std::vector<std::string>()> m_listMaterials;
    std::function<bool(std::string_view)> m_hasMaterial;
    std::function<MaterialSetEntry(std::string_view)> m_getMaterial;
    mutable std::map<std::string, MaterialSetEntry> m_cache;
};

enum class BuiltinMaterialSetTag {
    Palik,
    Cromer,
    Molec,
    Nff,
};

// TODO: implement material set loading for each built-in type
// TODO: builtin material sets must be singletons
std::shared_ptr<MaterialSet> getBuiltinMaterialSet(BuiltinMaterialSetTag tag);

//////////////////////////////////////////////////////////////
// tracing
//////////////////////////////////////////////////////////////

using TraceModeSequential = detail::ir::TraceModeSequential;
using TraceModeNonSequential = detail::ir::TraceModeNonSequential;
using TraceMode = detail::ir::TraceMode;

struct TraceParams {
    uint64_t seed;
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;
    common::RayAttrMask attrRecordMask;
    std::optional<int> maxBatchSize;

    /// material sets to use for refractive index lookups.
    /// refractive index lookups will be performed in the order of the material sets specified here.
    /// must not be empty.
    std::vector<std::shared_ptr<MaterialSet>> materialSets = { getBuiltinMaterialSet(BuiltinMaterialSetTag::Palik) };
};

}
