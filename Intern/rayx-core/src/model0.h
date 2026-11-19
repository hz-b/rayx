#pragma once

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
#include <type_traits>

#include "Core.h"

namespace {
template<class... Ts> struct overload : Ts... { using Ts::operator()...; };

template <typename ...Ts>
struct variant_cat;

template <typename ...Ts>
struct variant_cat<std::variant<Ts...>> {
    using type = std::variant<Ts...>;
};

template <typename ...Ts, typename ...Us>
struct variant_cat<std::variant<Ts...>, std::variant<Us...>> {
    using type = std::variant<Ts..., Us...>;
};

template <typename ...Ts, typename ...Us, typename ...Vars>
struct variant_cat<std::variant<Ts...>, std::variant<Us...>, Vars...> {
    using type = typename variant_cat<std::variant<Ts..., Us...>, Vars...>::type;
};

template <typename ...Vars>
using variant_cat_t = typename variant_cat<Vars...>::type;

template <typename T, typename Variant>
struct variant_contains;

template <typename T, typename ...Ts>
struct variant_contains<T, std::variant<Ts...>> : std::disjunction<std::is_same<T, Ts>...> {};

template <typename T, typename ...Ts>
inline constexpr bool variant_contains_v = variant_contains<T, std::variant<Ts...>>::value;

}  // unnamed namespace

namespace rayx::model0 {

// units and assumptions:
// - angle: rad
// - energy: eV
// - distance: mm
// - element backface hit: // TODO: should we ignore or absorb the ray?

//////////////////////////////////////////////////////////////
// types
//////////////////////////////////////////////////////////////

using RandCounter = uint64_t;
// TODO: we could use the tracer types instead. e.g. glm::tvec3<std::complex<double>>
using LocalElectricField = std::array<std::complex<double>, 2>;

//////////////////////////////////////////////////////////////
// rays
//////////////////////////////////////////////////////////////

enum class EventType {
    Uninitialized = 0,
    Emitted       = 1,
    HitElement    = 2,
    FatalError    = 3,
    Absorbed      = 4,
    BeyondHorizon = 5,
    TooManyEvents = 6,
};

// clang-format off
//    snake                upper_snake          camel              pascal             type
#define RAYX_RAY_ATTRS(X)                                                                                             \
    X(path_id,             PATH_ID,             pathId,            PathId,            uint64_t)             \
    X(path_event_id,       PATH_EVENT_ID,       pathEventId,       PathEventId,       uint32_t)             \
    X(position_x,          POSITION_X,          positionX,         PositionX,         double)               \
    X(position_y,          POSITION_Y,          positionY,         PositionY,         double)               \
    X(position_z,          POSITION_Z,          positionZ,         PositionZ,         double)               \
    X(direction_x,         DIRECTION_X,         directionX,        DirectionX,        double)               \
    X(direction_y,         DIRECTION_Y,         directionY,        DirectionY,        double)               \
    X(direction_z,         DIRECTION_Z,         directionZ,        DirectionZ,        double)               \
    X(electric_field_x,    ELECTRIC_FIELD_X,    electricFieldX,    ElectricFieldX,    std::complex<double>) \
    X(electric_field_y,    ELECTRIC_FIELD_Y,    electricFieldY,    ElectricFieldY,    std::complex<double>) \
    X(electric_field_z,    ELECTRIC_FIELD_Z,    electricFieldZ,    ElectricFieldZ,    std::complex<double>) \
    X(optical_path_length, OPTICAL_PATH_LENGTH, opticalPathLength, OpticalPathLength, double)               \
    X(energy,              ENERGY,              energy,            Energy,            double)               \
    X(order,               ORDER,               order,             Order,             int32_t)              \
    X(object_id,           OBJECT_ID,           objectId,          ObjectId,          int32_t)              \
    X(source_id,           SOURCE_ID,           sourceId,          SourceId,          int32_t)              \
    X(event_type,          EVENT_TYPE,          eventType,         EventType,         EventType)            \
    X(rand_counter,        RAND_COUNTER,        randCounter,       RandCounter,       RandCounter)
// clang-format on

enum class RayAttr {
#define X(snake, upper_snake, camel, pascal, type) pascal,
    RAYX_RAY_ATTRS(X)
#undef X
        Count,
};

// we use upper_snake case here, because it is coherent with python. in case there are string to mask conversions, the
// user will encoutner coherent names. the camel case and pascal case are only used in the C++ code, where they are more
// idiomatic.
inline constexpr std::array<std::string_view, static_cast<size_t>(RayAttr::Count)> rayAttrNames = {
#define X(snake, upper_snake, camel, pascal, type) #upper_snake,
    RAYX_RAY_ATTRS(X)
#undef X
};

enum class RayAttrMask : uint32_t {
#define X(snake, upper_snake, camel, pascal, type) pascal = 1 << static_cast<uint32_t>(RayAttr::pascal),
    RAYX_RAY_ATTRS(X)
#undef X
        Position  = PositionX | PositionY | PositionZ,
    Direction     = DirectionX | DirectionY | DirectionZ,
    ElectricField = ElectricFieldX | ElectricFieldY | ElectricFieldZ,
    Empty         = 0,
    All           = (1u << static_cast<uint32_t>(RayAttr::Count)) - 1,
};

inline constexpr RayAttrMask operator|(const RayAttrMask lhs, const RayAttrMask rhs) {
    return static_cast<RayAttrMask>(static_cast<std::underlying_type_t<RayAttrMask>>(lhs) | static_cast<std::underlying_type_t<RayAttrMask>>(rhs));
}
inline constexpr RayAttrMask operator&(const RayAttrMask lhs, const RayAttrMask rhs) {
    return static_cast<RayAttrMask>(static_cast<std::underlying_type_t<RayAttrMask>>(lhs) & static_cast<std::underlying_type_t<RayAttrMask>>(rhs));
}
inline constexpr RayAttrMask operator^(const RayAttrMask lhs, const RayAttrMask rhs) {
    return static_cast<RayAttrMask>(static_cast<std::underlying_type_t<RayAttrMask>>(lhs) ^ static_cast<std::underlying_type_t<RayAttrMask>>(rhs));
}
inline constexpr RayAttrMask operator~(const RayAttrMask lhs) {
    return static_cast<RayAttrMask>(~static_cast<std::underlying_type_t<RayAttrMask>>(lhs)) & RayAttrMask::All;
}
inline constexpr bool operator!(const RayAttrMask lhs) { return lhs == RayAttrMask::Empty; }
inline constexpr RayAttrMask& operator|=(RayAttrMask& lhs, const RayAttrMask rhs) { return lhs = lhs | rhs; }
inline constexpr RayAttrMask& operator&=(RayAttrMask& lhs, const RayAttrMask rhs) { return lhs = lhs & rhs; }
inline constexpr RayAttrMask& operator^=(RayAttrMask& lhs, const RayAttrMask rhs) { return lhs = lhs ^ rhs; }

inline constexpr RayAttrMask toMask(const RayAttr attr) {
    return static_cast<RayAttrMask>(1u << static_cast<std::underlying_type_t<RayAttrMask>>(attr));
}

struct Rays {
#define X(snake, upper_snake, camel, pascal, type) std::vector<type> camel;
    RAYX_RAY_ATTRS(X)
#undef X
};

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

struct ToroidialCurvature {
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

using Curvature = std::variant<FlatCurvature, QuadricCurvature, ToroidialCurvature, CubicCurvature>;

struct SlopeError {
    double saggitalRms;
    double meridionalRms;
};

using Material = std::string;

struct CoatingLayer {
    Material material;
    double thickness;
    double roughness;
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
    Material substrate;
    double substrateThickness;
    double substrateRoughness;
    Coating coating;
};

struct MirrorBehavior {
    Material substrate;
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

using Behavior = std::variant<DetectorBehavior, ApertureBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

struct SurfaceElement {
    // general object properties
    glm::dmat4 globalTransform;

    // general element properties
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

struct ValuesDistribution {
    std::vector<double> values;
    std::optional<std::vector<double>> weights; // if provided, must be same size as values and sum to 1.0; in case of ProductSource, the ray intensity is multiplied by the weight of the selected value.
    bool continuous; // TODO
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, ValuesDistribution>;
using ProductDistribution = std::variant<double, ValuesDistribution>;

inline bool isFixed(const Distribution& dist) {
    return std::visit(overload{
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
    return std::visit(overload{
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

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

// what we actuall need:
// easiely accessible point source
// random sampling -> PointSource
// uniform sampling -> ProductSource
// plane wave
// spherical wave

struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    double rayOffset;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    LocalElectricField polarization;

    bool isCoherent() const {
        return model0::isCoherent(rayOrigin, rayAngle, rayEnergy);
    }
};

struct ProductSource {
    glm::dmat4 globalTransform;

    int numRaysPerCombination;
    double rayOffset;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    LocalElectricField polarization;

    int numRays() const {
        auto count = [](const ProductDistribution& dist) -> int {
            return std::visit(overload{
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
        return model0::isCoherent(rayOrigin, rayAngle, rayEnergy);
    }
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
using Object = variant_cat_t<Element, Source>;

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

constexpr bool isSource(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isSource<std::decay_t<T>>(); }, object);
}

struct Beamline {
    std::vector<Object> objects;
};

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

struct TraceModeSequential {};
struct TraceModeNonSequential { std::optional<int> maxEvents; }; // TODO: indicate that the default is a computed number of maxEvents, not infinite
using TraceMode = std::variant<TraceModeSequential, TraceModeNonSequential>;

struct TraceParams {
    uint64_t seed;
    TraceMode traceMode;
    std::vector<bool> objectRecordMask;
    RayAttrMask attrRecordMask;
    std::optional<int> maxBatchSize;
};

}
