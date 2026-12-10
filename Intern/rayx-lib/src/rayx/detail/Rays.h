#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <ostream>
#include <string_view>
#include <type_traits>
#include <vector>

namespace rayx {

using RngCtr = uint64_t;

// clang-format off
//  name            value
// The values are what an h5 file stores for an event type, so they are spelled out and must not change.
#define RAYX_EVENT_TYPES(X)  \
    X(Uninitialized,  0)     \
    X(Emitted,        1)     \
    X(HitElement,     2)     \
    X(FatalError,     3)     \
    X(Absorbed,       4)     \
    X(BeyondHorizon,  5)     \
    X(TooManyEvents,  6)
// clang-format on

enum class EventType {
#define X(name, value) name = value,
    RAYX_EVENT_TYPES(X)
#undef X
};

/// the name of `eventType`, e.g. "HitElement"; a value outside the enum prints as "EventType(<number>)"
inline std::ostream& operator<<(std::ostream& os, const EventType eventType) {
    switch (eventType) {
#define X(name, value)    \
    case EventType::name: \
        return os << #name;
        RAYX_EVENT_TYPES(X)
#undef X
    }
    return os << "EventType(" << static_cast<int>(eventType) << ")";
}

// clang-format off
//    snake                upper_snake          camel              pascal             type
#define RAYX_RAY_ATTRS(X)                                                                                             \
    X(path_id,             PATH_ID,             pathId,            PathId,            int32_t)              \
    X(path_event_id,       PATH_EVENT_ID,       pathEventId,       PathEventId,       int32_t)              \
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
    X(event_type,          EVENT_TYPE,          eventType,         EventType,         rayx::EventType)            \
    X(rng_ctr,             RNG_CTR,             rngCtr,            RngCtr,            rayx::RngCtr)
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

/// whether `haystack` holds at least one attribute of `needles`
inline constexpr bool containsAnyOf(const RayAttrMask haystack, const RayAttrMask needles) { return !!(haystack & needles); }

/// whether `haystack` holds every attribute of `needles`. same as containsAnyOf for a single attribute, but not for a
/// combined mask like RayAttrMask::Position
inline constexpr bool containsAllOf(const RayAttrMask haystack, const RayAttrMask needles) { return (haystack & needles) == needles; }

inline constexpr RayAttrMask toMask(const RayAttr attr) {
    return static_cast<RayAttrMask>(1u << static_cast<std::underlying_type_t<RayAttrMask>>(attr));
}

/// the attributes in `mask` by name, e.g. "POSITION_X | ENERGY"
inline std::ostream& operator<<(std::ostream& os, const RayAttrMask mask) {
    auto first = true;

    for (size_t i = 0; i < static_cast<size_t>(RayAttr::Count); ++i) {
        if (!containsAnyOf(mask, toMask(static_cast<RayAttr>(i)))) continue;
        os << (first ? "" : " | ") << rayAttrNames[i];
        first = false;
    }

    if (first) os << "Empty";
    return os;
}

/**
 *  The events of a trace, one column per attribute; an attribute that was not recorded has an empty column.
 *
 *  Per event:
 *  - path_id: a running number over the rays of a trace, the sources' rays one after another in beamline order, each
 *    source's rays in its own order. In sequential tracing there is one source, so it is the ray's index there.
 *  - path_event_id: counts the events of a path up from 0, without gaps. Event 0 is the emission at the source
 *    (EventType::Emitted), then one event per element hit. A ray ends when it hits no more element: in sequential
 *    tracing at the first element it misses, in non-sequential tracing when no element is ahead of it. Nothing is
 *    recorded for the miss. Absorbed ends a path.
 *  - object_id: the index in Beamline::objects of the object the event happened at; at the emission, the source.
 *  - source_id: the index in Beamline::objects of the source that emitted the ray, wherever it is among the objects.
 *    The same for every event of a path.
 *  - position, direction, electric_field: in the frame of the object the event happened at. The direction is a unit
 *    vector, the one the ray leaves with, and the field is transverse to it (see ElectricField.h for its convention).
 *  - optical_path_length [mm]: grows by the distance travelled between events.
 *  - energy [eV]: never changes along a path; no element changes a photon's energy.
 *
 *  |E|^2 never increases along a path, since no element amplifies.
 */
struct Rays {
#define X(snake, upper_snake, camel, pascal, type) std::vector<type> camel;
    RAYX_RAY_ATTRS(X)
#undef X

    /// the attributes that hold data, i.e. whose column is not empty
    RayAttrMask attrMask() const {
        auto mask = RayAttrMask::Empty;
#define X(snake, upper_snake, camel, pascal, type) \
    if (!camel.empty()) mask |= RayAttrMask::pascal;
        RAYX_RAY_ATTRS(X)
#undef X
        return mask;
    }

    /// the number of events: the length of the first column that holds data, 0 if none does
    int size() const {
#define X(snake, upper_snake, camel, pascal, type) \
    if (!camel.empty()) return static_cast<int>(camel.size());
        RAYX_RAY_ATTRS(X)
#undef X
        return 0;
    }

    /// whether every column that holds data has the same length
    bool isValid() const {
        const auto n = size();
#define X(snake, upper_snake, camel, pascal, type) \
    if (!camel.empty() && static_cast<int>(camel.size()) != n) return false;
        RAYX_RAY_ATTRS(X)
#undef X
        return true;
    }
};

}  // namespace rayx
