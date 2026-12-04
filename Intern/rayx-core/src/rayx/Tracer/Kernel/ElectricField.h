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

struct RotationBase {
    glm::dvec3 right;
    glm::dvec3 up;
    glm::dvec3 forward;
};

/**
 *  Computes a base given a forward vector.
 *
 *  A convention for the up and right vectors is implemented, making this function well defined for
 *  all forward directions.
 *
 *  TODO(Sven): this convention should be exchanged with one that does not branch
 */
ALPAKA_FN_ACC inline RotationBase forwardVectorToBaseConvention(const glm::dvec3 forward) {
    glm::dvec3 up;
    glm::dvec3 right;

    // test if the forward vector is close to being vertical
    const auto close_to_vertical = glm::abs(glm::dot(forward, glm::dvec3(0, 1, 0))) > .5;

    // if the forward vector is not close to being vertical, we initialize the up vector to (0, 1, 0)
    if (!close_to_vertical) {
        up    = glm::dvec3(0, 1, 0);
        right = glm::normalize(glm::cross(up, forward));
        up    = glm::normalize(glm::cross(forward, right));
    }

    // otherwise initialize the right vector to (1, 0, 0)
    else {
        right = glm::dvec3(1, 0, 0);
        up    = glm::normalize(glm::cross(forward, right));
        right = glm::normalize(glm::cross(up, forward));
    }

    return RotationBase{
        .right   = right,
        .up      = up,
        .forward = forward,
    };
}

/// Computes a rotation matrix given a forward vector. Can be used to align an object with a direction.
ALPAKA_FN_ACC inline glm::dmat3 rotationMatrixWithBaseConvention(const glm::dvec3 forward) {
    const auto base = forwardVectorToBaseConvention(forward);
    return glm::dmat3(base.right, base.up, base.forward);
}

ALPAKA_FN_ACC inline glm::dmat3 rotationMatrix(const glm::dvec3 forward, const glm::dvec3 up) {
    const auto right = glm::cross(up, forward);
    return glm::dmat3(right, up, forward);
}

//////////////////////////////////////////////////////////////
// conversion between local and global electric field
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline ElectricField localToGlobalElectricFieldWithBaseConvention(const LocalElectricField localField, const glm::dvec3 forward) {
    return rotationMatrixWithBaseConvention(forward) * ElectricField(localField, complex::Complex{0, 0});
}

ALPAKA_FN_ACC inline ElectricField localToGlobalElectricField(const LocalElectricField localField, const glm::dvec3 forward,
                                                              const glm::dvec3 up) {
    return rotationMatrix(forward, up) * ElectricField(localField, complex::Complex{0, 0});
}

ALPAKA_FN_ACC inline ElectricField localToGlobalElectricField(const LocalElectricField localField, const glm::dmat3 rotation) {
    return rotation * ElectricField(localField, complex::Complex{0, 0});
}

}  // namespace rayx::detail::kernel
