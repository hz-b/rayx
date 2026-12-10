/**
 *  @file
 *  @brief Pointers into the ray attribute arrays, as a kernel sees them.
 *
 *  Analogous to `rayx::Rays`, with a pointer per attribute instead of a vector.
 *
 *  Note the electric field attributes are `std::complex<double>` -- the public storage type -- while
 *  the kernel works in `kernel::ElectricField` over `alpaka::Complex`. loadRay and storeRay in
 *  Kernel/RecordEvent.h are the boundary, and the conversion is implicit and free in both directions because alpaka::Complex has
 *  the same layout and converting constructors. See Kernel/Complex.h.
 */

#pragma once

#include "rayx/detail/Rays.h"

namespace rayx::detail {

struct RaysView {
#define X(snake, upper_snake, camel, pascal, type) type* camel;
    RAYX_RAY_ATTRS(X)
#undef X
};

}  // namespace rayx::detail
