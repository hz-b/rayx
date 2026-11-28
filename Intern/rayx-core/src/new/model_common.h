#pragma once

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string_view>
#include <type_traits>
#include <vector>

/**
 *  common across api and core.
 *  this file should only contain types that are used in both api and core. if the meaning of a type is different in api and core, it should be
 * defined in the respective namespace, and not here.
 */
namespace rayx::common {

//////////////////////////////////////////////////////////////
// types
//////////////////////////////////////////////////////////////

using RandCounter = uint64_t;
// TODO: we could use the tracer types instead. e.g. glm::tvec3<std::complex<double>>
using LocalElectricField = std::array<std::complex<double>, 2>;
using ElectricField      = std::array<std::complex<double>, 3>;

enum class EventType {
    Uninitialized = 0,
    Emitted       = 1,
    HitElement    = 2,
    FatalError    = 3,
    Absorbed      = 4,
    BeyondHorizon = 5,
    TooManyEvents = 6,
};

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

/// the refractive index of one material over energy. must be sorted by energy in ascending order
struct MaterialSetEntry {
    std::vector<double> energies;
    std::vector<std::complex<double>> refractiveIndices;  // must be same size as energies
};

//////////////////////////////////////////////////////////////
// rays
//////////////////////////////////////////////////////////////

// clang-format off
//    snake                upper_snake          camel              pascal             type
// TODO: object_id and source_id are kinda missleading. what do they mean? be more explicit!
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
    X(event_type,          EVENT_TYPE,          eventType,         EventType,         rayx::common::EventType)            \
    X(rand_counter,        RAND_COUNTER,        randCounter,       RandCounter,       rayx::common::RandCounter)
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

/// the attributes in `mask` by name, e.g. "POSITION_X | ENERGY"
inline std::ostream& operator<<(std::ostream& os, const RayAttrMask mask) {
    auto first = true;

    for (size_t i = 0; i < static_cast<size_t>(RayAttr::Count); ++i) {
        if (!(mask & toMask(static_cast<RayAttr>(i)))) continue;
        os << (first ? "" : " | ") << rayAttrNames[i];
        first = false;
    }

    if (first) os << "Empty";
    return os;
}

struct Rays {
#define X(snake, upper_snake, camel, pascal, type) std::vector<type> camel;
    RAYX_RAY_ATTRS(X)
#undef X
};

}  // namespace rayx::common
