#pragma once

#include <alpaka/core/Common.hpp>
#include <glm/glm.hpp>
#include <type_traits>

#include "rayx/detail/Rays.h"
#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "rayx/detail/Tracer/Kernel/Rng.h"

namespace rayx::detail {

// TODO: we may want to work on rays in SoA fashion.
/**
 *  One ray as a kernel works on it.
 *
 *  Padded for optimal memory access on the CPU; the GPU does not care as long as Ray stays in
 *  registers. Not copyable, because it holds a Rng -- which keeps costly copies from happening by
 *  accident.
 */
struct Ray {
    // keep position and direction together for better cache performance, since they are likely to be used together
    glm::dvec3 position;
    glm::dvec3 direction;

    double energy;
    double optical_path_length;

    // the KERNEL field type (glm::tvec3 over alpaka::Complex), not the public
    // rayx::ElectricField -- see Kernel/ElectricField.h for why the two are separate
    kernel::ElectricField electric_field;

    Rng rng;  // deletes copy constructor/assignment

    int path_id;
    int path_event_id;
    int order;
    int object_id;
    int source_id;
    EventType event_type;
};

// make sure Ray is not copy constructable/assignable to protect it from costly copies
static_assert(!std::is_copy_constructible_v<Ray> && !std::is_copy_assignable_v<Ray>);

/**
 *  The member of `ray` that holds attribute `A`, as a reference; const if `ray` is.
 *
 *  This is the one place that maps the ray attributes of rayx/detail/Rays.h onto the members of Ray.
 *  loadRay and storeRay iterate RAYX_RAY_ATTRS through it, so an attribute added there without a
 *  mapping here is a compile error rather than a silently dropped column.
 */
template <auto...>
inline constexpr bool dependent_false_v = false;

template <RayAttr A, typename R>
    requires std::is_same_v<std::remove_const_t<R>, Ray>
ALPAKA_FN_ACC inline auto& mapRayAttr(R& __restrict ray) {
    if constexpr (A == RayAttr::PathId)
        return ray.path_id;
    else if constexpr (A == RayAttr::PathEventId)
        return ray.path_event_id;
    else if constexpr (A == RayAttr::PositionX)
        return ray.position.x;
    else if constexpr (A == RayAttr::PositionY)
        return ray.position.y;
    else if constexpr (A == RayAttr::PositionZ)
        return ray.position.z;
    else if constexpr (A == RayAttr::DirectionX)
        return ray.direction.x;
    else if constexpr (A == RayAttr::DirectionY)
        return ray.direction.y;
    else if constexpr (A == RayAttr::DirectionZ)
        return ray.direction.z;
    else if constexpr (A == RayAttr::ElectricFieldX)
        return ray.electric_field.x;
    else if constexpr (A == RayAttr::ElectricFieldY)
        return ray.electric_field.y;
    else if constexpr (A == RayAttr::ElectricFieldZ)
        return ray.electric_field.z;
    else if constexpr (A == RayAttr::OpticalPathLength)
        return ray.optical_path_length;
    else if constexpr (A == RayAttr::Energy)
        return ray.energy;
    else if constexpr (A == RayAttr::Order)
        return ray.order;
    else if constexpr (A == RayAttr::ObjectId)
        return ray.object_id;
    else if constexpr (A == RayAttr::SourceId)
        return ray.source_id;
    else if constexpr (A == RayAttr::EventType)
        return ray.event_type;
    else if constexpr (A == RayAttr::RngCtr)
        return ray.rng.counter;
    else
        static_assert(dependent_false_v<A>, "missing mapping of ray attribute to Ray member");
}

}  // namespace rayx::detail
