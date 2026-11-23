#pragma once

/*
 * rules:
 * - alias ir until it diverges
 */

#include <algorithm>
#include <array>
#include <complex>
#include <cstdint>
#include <format>
#include <functional>
#include <glm.hpp>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

// TODO: decide wether we want to ship ir to the user or not. right now we do ship it
// if we dont want to, then we have to define common enums in common.h and use no aliases here
#include "model_ir.h"

namespace rayx::api {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

using UnlimitedArea = rayx::detail::ir::UnlimitedArea;
using RectArea      = rayx::detail::ir::RectArea;
using EllipseArea   = rayx::detail::ir::EllipseArea;
using TrapezoidArea = rayx::detail::ir::TrapezoidArea;

using Area            = rayx::detail::ir::Area;
using LimitedArea     = rayx::detail::ir::LimitedArea;
using DiffractiveArea = rayx::detail::ir::DiffractiveArea;

using ToroidType       = rayx::detail::ir::ToroidType;
using FlatCurvature    = rayx::detail::ir::FlatCurvature;
using QuadricCurvature = rayx::detail::ir::QuadricCurvature;
using ToroidCurvature  = rayx::detail::ir::ToroidCurvature;
using CubicCurvature   = rayx::detail::ir::CubicCurvature;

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

using SlopeError = rayx::detail::ir::SlopeError;

using Material = std::string;

struct CoatingLayer {
    Material material;
    double thickness;
    double roughness;
};

using Coating = std::vector<CoatingLayer>;

using DetectorBehavior = rayx::detail::ir::DetectorBehavior;
using ApertureBehavior = rayx::detail::ir::ApertureBehavior;
using SlitBehavior     = rayx::detail::ir::SlitBehavior;
using GratingBehavior  = rayx::detail::ir::GratingBehavior;
using RzpBehavior      = rayx::detail::ir::RzpBehavior;
using CrystalBehavior  = rayx::detail::ir::CrystalBehavior;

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

using UniformDistribution  = rayx::detail::ir::UniformDistribution;
using GaussianDistribution = rayx::detail::ir::GaussianDistribution;
using ValuesDistribution   = rayx::detail::ir::ValuesDistribution;
using Distribution         = rayx::detail::ir::Distribution;
using ProductDistribution  = rayx::detail::ir::ProductDistribution;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

}  // namespace rayx::api

namespace rayx::detail {

inline bool isFixed(const rayx::api::Distribution& dist) {
    return std::visit(rayx::detail::overload{
                          [](double) { return true; },
                          [](const rayx::api::UniformDistribution& d) { return d.width == 0; },
                          [](const rayx::api::GaussianDistribution& d) { return d.standardDeviation == 0; },
                          [](const rayx::api::ValuesDistribution& d) {
                              return std::all_of(d.values.begin(), d.values.end(), [&](double v) { return v == d.values.front(); });
                          },
                      },
                      dist);
}

inline bool isFixed(const rayx::api::ProductDistribution& dist) {
    return std::visit(rayx::detail::overload{
                          [](double) { return true; },
                          [](const rayx::api::ValuesDistribution& d) {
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

namespace rayx::api {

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
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    common::LocalElectricField polarization;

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

using UndulatorSigmaType    = rayx::detail::ir::UndulatorSigmaType;
using SimpleUndulatorSource = rayx::detail::ir::SimpleUndulatorSource;

using ElectronEnergyOrientation = rayx::detail::ir::ElectronEnergyOrientation;
using DipoleSource              = rayx::detail::ir::DipoleSource;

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

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

using MaterialSetEntry = rayx::detail::ir::MaterialSetEntry;

// TODO: what happens if there is only 1 energy for a material? will the binrary search during trace find it?
/**
 *  thread-safe. the functions passed in must be thread-safe themselves.
 *  a set constructed from a map keeps its materials in the cache only.
 */
class MaterialSet {
  public:
    MaterialSet(std::function<bool(std::string_view)> hasMaterial, std::function<std::vector<std::string>()> listMaterials,
                std::function<MaterialSetEntry(std::string_view)> getMaterial)
        : m_listMaterials(std::move(listMaterials)), m_hasMaterial(std::move(hasMaterial)), m_getMaterial(std::move(getMaterial)) {}

    /// the materials go straight into the cache, so they are held in memory only once. no functions are needed.
    MaterialSet(std::map<std::string, MaterialSetEntry> materials) {
        m_cache.merge(materials);  // moves the map nodes, the tables are not copied
    }

    // not movable because of the mutex. material sets are shared via std::shared_ptr anyway.
    MaterialSet(const MaterialSet&) = delete;
    MaterialSet(MaterialSet&&)      = delete;

    MaterialSet& operator=(const MaterialSet&) = delete;
    MaterialSet& operator=(MaterialSet&&)      = delete;

    std::vector<std::string> listMaterials() const {
        if (m_listMaterials) return m_listMaterials();

        // constructed from a map: all materials are in the cache
        std::lock_guard lock(m_mutex);
        std::vector<std::string> result;
        result.reserve(m_cache.size());
        for (const auto& [name, _] : m_cache) result.push_back(name);
        return result;
    }

    bool hasMaterial(std::string_view material) const {
        {
            std::lock_guard lock(m_mutex);
            if (m_cache.contains(material)) return true;
        }
        return m_hasMaterial && m_hasMaterial(material);
    }

    /// the returned reference stays valid as long as this material set exists
    const MaterialSetEntry& getMaterial(std::string_view material) const {
        {
            std::lock_guard lock(m_mutex);
            if (auto it = m_cache.find(material); it != m_cache.end()) return it->second;
        }

        if (!m_getMaterial) throw std::runtime_error(std::format("material not found: '{}'", material));

        // load outside the lock: it may be slow, or call into python and wait for the GIL while another thread holds it
        auto entry = m_getMaterial(material);

        std::lock_guard lock(m_mutex);
        // if another thread loaded the same material in the meantime, its entry is kept and ours is dropped
        return m_cache.try_emplace(std::string(material), std::move(entry)).first->second;
    }

  private:
    std::function<std::vector<std::string>()> m_listMaterials;
    std::function<bool(std::string_view)> m_hasMaterial;
    std::function<MaterialSetEntry(std::string_view)> m_getMaterial;

    // std::less<> allows lookups with std::string_view, without constructing a std::string
    mutable std::map<std::string, MaterialSetEntry, std::less<>> m_cache;  // holds all materials if constructed from a map
    mutable std::mutex m_mutex;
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

using TraceModeSequential    = rayx::detail::ir::TraceModeSequential;
using TraceModeNonSequential = rayx::detail::ir::TraceModeNonSequential;
using TraceMode              = rayx::detail::ir::TraceMode;

struct TraceParams {
    uint64_t seed;
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;
    common::RayAttrMask attrRecordMask;
    std::optional<int> maxBatchSize;

    /// material sets to use for refractive index lookups.
    /// fallback order: the first material set is checked first, then the second, etc.
    /// must not be empty.
    std::vector<std::shared_ptr<MaterialSet>> materialSets = {getBuiltinMaterialSet(BuiltinMaterialSetTag::Palik)};
};

}  // namespace rayx::api
