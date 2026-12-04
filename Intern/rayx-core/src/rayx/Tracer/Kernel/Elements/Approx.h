/**
 *  @file
 *  @brief Fast approximations of elementary functions.
 */

#pragma once

#include <alpaka/core/Common.hpp>

namespace rayx::detail::kernel {

/**
 *  `a` raised to the integer power `b`, by repeated multiplication.
 *
 *  NOTE: a negative `b` returns 1. Nothing passes one.
 */
ALPAKA_FN_ACC double dpow(double a, int b);

}  // namespace rayx::detail::kernel
