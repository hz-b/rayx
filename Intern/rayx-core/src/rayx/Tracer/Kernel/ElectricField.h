/**
 *  @file
 *  @brief The kernel's electric field, its propagation and its rotation into the global frame.
 *
 *  These types live in `rayx::detail::kernel` rather than `rayx::detail` on purpose. `rayx` already
 *  has a public `ElectricField` and `LocalElectricField` (rayx/ElectricField.h, built on
 *  `std::complex` and `std::array`), which is what the model layers use for source polarization.
 *  Putting the kernel's meaning under the same name one namespace down would make an unqualified
 *  `LocalElectricField` inside `rayx::detail::model_ir` resolve to whichever header was included
 *  first. A nested namespace cannot be found by accident, so the two meanings stay apart.
 *
 *  Kernel code gets the short names with `using namespace kernel;` inside `rayx::detail`. Do not
 *  put that directive in a header -- it would reintroduce exactly the ambiguity above.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

#include "rayx/Tracer/Kernel/Complex.h"
#include "rayx/Tracer/Kernel/Constants.h"

namespace rayx::detail::kernel {

using LocalElectricField = cvec2;
using ElectricField      = cvec3;
using Stokes             = glm::dvec4;  ///< I, Q, U, V

//////////////////////////////////////////////////////////////
// intensity and polarization
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline double intensity(const LocalElectricField field) {
    const auto mag = complex::abs(field);
    return glm::dot(mag, mag);
}

ALPAKA_FN_ACC inline double intensity(const ElectricField field) {
    const auto mag = complex::abs(field);
    return glm::dot(mag, mag);
}

/**
 *  Advances an electric field propagating along a given optical path length.
 *  @param field Electric field of incident photon
 *  @param waveLength Wavelength of incident photon (in nanometers)
 *  @param opticalPathLength Optical path length traveled (in millimeters)
 *  @return Advanced electric field
 */
ALPAKA_FN_ACC inline ElectricField advanceElectricField(const ElectricField field, double waveLength, const double opticalPathLength) {
    // bring wavelength from nanometers into millimeters
    waveLength /= 1e6;

    // compute wave number (2pi / lambda), since opticalPathLength already includes IOR
    const double waveNumber = 2.0 * PI / waveLength;

    // reduce the distance modulo wavelength to avoid large angle errors
    const double reducedDistance = std::fmod(opticalPathLength, waveLength);

    // compute the phase shift
    const double deltaPhi = waveNumber * reducedDistance;

    // apply the phase shift as a complex exponential
    const auto phaseShift = complex::exp(complex::Complex(0.0, deltaPhi));

    return field * phaseShift;
}

//////////////////////////////////////////////////////////////
// rotation of the electric field
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline glm::dmat3 rotationMatrix(const glm::dvec3 forward, const glm::dvec3 up) {
    const auto right = glm::cross(up, forward);
    return glm::dmat3(right, up, forward);
}

/**
 *  `field` rotated by the smallest rotation that takes the direction `from` onto `to`, both unit vectors: for elements
 *  that turn a ray without a law for its polarization, such as gratings and slits. It keeps the intensity and the
 *  phase, and a field perpendicular to `from` comes out perpendicular to `to`.
 *
 *  The rotation is I + [v]x + [v]x^2 / (1 + c), with v = from x to and c = from . to, which needs no normalization of
 *  the axis. Opposite directions have no smallest rotation; there the field is turned by half a turn about an axis
 *  perpendicular to `from`.
 */
ALPAKA_FN_ACC inline ElectricField rotateFieldWithDirection(const ElectricField field, const glm::dvec3 from, const glm::dvec3 to) {
    const auto c = glm::dot(from, to);

    if (c < -1.0 + 1e-12) {
        const auto helper = glm::abs(from.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
        const auto axis   = glm::normalize(glm::cross(from, helper));
        const auto half   = 2.0 * glm::outerProduct(axis, axis) - glm::dmat3(1.0);  // rotation by pi about axis
        return half * field;
    }

    const auto v = glm::cross(from, to);
    // the cross product matrix [v]x, column by column
    const auto vx       = glm::dmat3(glm::dvec3(0, v.z, -v.y), glm::dvec3(-v.z, 0, v.x), glm::dvec3(v.y, -v.x, 0));
    const auto rotation = glm::dmat3(1.0) + vx + vx * vx / (1.0 + c);
    return rotation * field;
}

//////////////////////////////////////////////////////////////
// conversion between local and global electric field
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline ElectricField localToGlobalElectricField(const LocalElectricField localField, const glm::dvec3 forward,
                                                              const glm::dvec3 up) {
    return rotationMatrix(forward, up) * ElectricField(localField, complex::Complex{0, 0});
}

ALPAKA_FN_ACC inline ElectricField localToGlobalElectricField(const LocalElectricField localField, const glm::dmat3 rotation) {
    return rotation * ElectricField(localField, complex::Complex{0, 0});
}

//////////////////////////////////////////////////////////////
// conversion from Stokes to electric field
//////////////////////////////////////////////////////////////

/**
 *  A local field with the intensity and polarization of `stokes`, in the textbook convention for a field (Ex, Ey):
 *  I = |Ex|^2 + |Ey|^2, Q = |Ex|^2 - |Ey|^2, U = 2 Re(conj(Ex) Ey), V = 2 Im(conj(Ex) Ey). A single coherent field can
 *  only describe fully polarized light, so for partially polarized light U and V are rescaled to full polarization,
 *  keeping I and Q.
 */
ALPAKA_FN_ACC inline LocalElectricField stokesToLocalElectricField(const Stokes stokes) {
    const auto x_real  = glm::sqrt((stokes.x + stokes.y) / 2.0);
    const auto y_mag   = glm::sqrt((stokes.x - stokes.y) / 2.0);
    const auto y_theta = glm::atan(stokes.w, stokes.z);
    const auto y       = complex::polar(y_mag, y_theta);
    return LocalElectricField(complex::Complex{x_real, 0}, y);
}

}  // namespace rayx::detail::kernel
