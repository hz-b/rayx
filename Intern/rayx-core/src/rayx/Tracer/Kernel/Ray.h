#pragma once

#include <glm.hpp>
#include <type_traits>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/ElectricField.h"
#include "rayx/Tracer/Kernel/Rand.h"

namespace rayx::detail {

// TODO: we may want to work on rays in SoA fashion.
/**
 *  One ray as a kernel works on it. Ported from old/Shader/Ray.h.
 *
 *  Padded for optimal memory access on the CPU; the GPU does not care as long as Ray stays in
 *  registers. Not copyable, because it holds a Rand -- which keeps costly copies from happening by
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

    Rand rand;  // deletes copy constructor/assignment

    int path_id;
    int path_event_id;
    int order;
    int object_id;
    int source_id;
    EventType event_type;
};

// make sure Ray is not copy constructable/assignable to protect it from costly copies
static_assert(!std::is_copy_constructible_v<Ray> && !std::is_copy_assignable_v<Ray>);

}  // namespace rayx::detail
