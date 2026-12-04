/**
 *  @file
 *  @brief Diffraction at slits and zone plates, sampled by rejection.
 */

#pragma once

#include <alpaka/core/Common.hpp>

namespace rayx::detail {
struct Rand;
}

namespace rayx::detail::kernel {

// Calculates the factorial of n: n!
ALPAKA_FN_ACC double fact(int n);

/// returns first bessel function of parameter v
ALPAKA_FN_ACC double bessel1(double v);

/**
 *  calculates the Bessel diffraction effects on circular slits and on circular zoneplates
 *  @param radius radius < 0 (mm)
 *  @param wl wavelength (nm)
 *  @param dphi, dpsi angles of diffracted ray
 *  @return results stored in dphi, dpsi (inout)
 */
ALPAKA_FN_ACC void bessel_diff(double radius, double wl, double& __restrict dphi, double& __restrict dpsi, Rand& __restrict rand);

/**
 *  calculates fraunhofer diffraction effects on rectangular slits
 *  @param dim dimension (x or y) (mm)
 *  @param wl wavelength (nm)
 *  @param dAngle diffraction angle (inout)
 *  @return result stored in dAngle
 */
ALPAKA_FN_ACC void fraun_diff(double dim, double wl, double& __restrict dAngle, Rand& __restrict rand);

}  // namespace rayx::detail::kernel
