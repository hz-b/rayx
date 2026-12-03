/**
 *  @file
 *  @brief Pointers into the ray attribute arrays, as a kernel sees them.
 *  Ported from old/Shader/RaysPtr.h.
 *
 *  Analogous to `rayx::Rays`, with a pointer per attribute instead of a vector. The struct itself
 *  previously lived in an anonymous namespace inside Tracer/TracerImpl.h; it moved here because
 *  TraceKernelConstState needs it and that is kernel-side.
 *
 *  Note the electric field attributes are `std::complex<double>` -- the public storage type -- while
 *  the kernel works in `kernel::ElectricField` over `alpaka::Complex`. The accessors below are the
 *  boundary, and the conversion is implicit and free in both directions because alpaka::Complex has
 *  the same layout and converting constructors. See Kernel/Complex.h.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/ElectricField.h"

namespace rayx::detail {

struct RaysView {
#define X(snake, upper_snake, camel, pascal, type) type* camel;
    RAYX_RAY_ATTRS(X)
#undef X

    ALPAKA_FN_ACC glm::dvec3 position(const int i) const { return glm::dvec3(positionX[i], positionY[i], positionZ[i]); }
    ALPAKA_FN_ACC void position(const int i, const glm::dvec3 position) {
        positionX[i] = position.x;
        positionY[i] = position.y;
        positionZ[i] = position.z;
    }

    ALPAKA_FN_ACC glm::dvec3 direction(const int i) const { return glm::dvec3(directionX[i], directionY[i], directionZ[i]); }
    ALPAKA_FN_ACC void direction(const int i, const glm::dvec3 direction) {
        directionX[i] = direction.x;
        directionY[i] = direction.y;
        directionZ[i] = direction.z;
    }

    ALPAKA_FN_ACC kernel::ElectricField electricField(const int i) const {
        return kernel::ElectricField(electricFieldX[i], electricFieldY[i], electricFieldZ[i]);
    }
    ALPAKA_FN_ACC void electricField(const int i, const kernel::ElectricField electricField) {
        electricFieldX[i] = electricField.x;
        electricFieldY[i] = electricField.y;
        electricFieldZ[i] = electricField.z;
    }
};

}  // namespace rayx::detail
