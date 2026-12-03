/**
 *  @file
 *  @brief Ported from old/Shader/Approx.h.
 */

#pragma once

#include <alpaka/core/Common.hpp>

namespace rayx::detail::kernel {

/**
 *  `a` raised to the integer power `b`, by repeated multiplication.
 *
 *  NOTE: a negative `b` returns 1, as it did in the old code. Nothing passes one.
 */
ALPAKA_FN_ACC double dpow(double a, int b);

}  // namespace rayx::detail::kernel
