/**
 *  @file
 *  @brief The kernel's electric field, Stokes vector and the conversions between them.
 *  Ported from old/Shader/ElectricField.h.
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

using Stokes             = glm::dvec4;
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

ALPAKA_FN_ACC inline double intensity(const Stokes stokes) { return stokes.x; }

ALPAKA_FN_ACC inline double degreeOfPolarization(const Stokes stokes) {
    return glm::length(glm::dvec3(stokes.y, stokes.z, stokes.w)) / stokes.x;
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

// the returned local field drops the forward component, which is why a cvec3 narrows to a cvec2 here
ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricFieldWithBaseConvention(const ElectricField field, const glm::dvec3 forward) {
    return glm::transpose(rotationMatrixWithBaseConvention(forward)) * field;
}

ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricField(const ElectricField field, const glm::dvec3 forward, const glm::dvec3 up) {
    return glm::transpose(rotationMatrix(forward, up)) * field;
}

/// unlike the overloads above, this one does not transpose -- pass the already inverted rotation
ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricField(const ElectricField field, const glm::dmat3 rotation) {
    return rotation * field;
}

//////////////////////////////////////////////////////////////
// conversion between Stokes and electric field
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline Stokes localElectricFieldToStokes(const LocalElectricField field) {
    const auto mag   = complex::abs(field);
    const auto theta = complex::arg(field);

    return Stokes(mag.x * mag.x + mag.y * mag.y, mag.x * mag.x - mag.y * mag.y, 2.0 * mag.x * mag.y * glm::cos(theta.x - theta.y),
                  2.0 * mag.x * mag.y * glm::sin(theta.x - theta.y));
}

/**
 *  A single coherent field can only represent fully polarized light, so this inverts
 *  localElectricFieldToStokes only when I^2 == Q^2 + U^2 + V^2. For a partially polarized Stokes
 *  vector the round trip returns U and V rescaled to full polarization, keeping I and Q.
 */
ALPAKA_FN_ACC inline LocalElectricField stokesToLocalElectricField(const Stokes stokes) {
    const auto x_real  = glm::sqrt((stokes.x + stokes.y) / 2.0);
    const auto y_mag   = glm::sqrt((stokes.x - stokes.y) / 2.0);
    const auto y_theta = -1.0 * glm::atan(stokes.w, stokes.z);
    const auto y       = complex::polar(y_mag, y_theta);
    return LocalElectricField({x_real, 0}, y);
}

ALPAKA_FN_ACC inline ElectricField stokesToElectricFieldWithBaseConvention(const Stokes stokes, const glm::dvec3 forward) {
    return localToGlobalElectricFieldWithBaseConvention(stokesToLocalElectricField(stokes), forward);
}

ALPAKA_FN_ACC inline ElectricField stokesToElectricField(const Stokes stokes, const glm::dvec3 forward, const glm::dvec3 up) {
    return localToGlobalElectricField(stokesToLocalElectricField(stokes), forward, up);
}

ALPAKA_FN_ACC inline ElectricField stokesToElectricField(const Stokes stokes, const glm::dmat3 rotation) {
    return rotation * ElectricField(stokesToLocalElectricField(stokes), complex::Complex{0, 0});
}

// NOTE: the three functions below were declared returning ElectricField in old/Shader/ElectricField.h
// while returning a Stokes, which silently truncated a dvec4 into a cvec3. Nothing called them, in
// old/ or in the tests, so it never showed. Corrected to Stokes here.
ALPAKA_FN_ACC inline Stokes electricFieldToStokesWithBaseConvention(const ElectricField field, const glm::dvec3 forward) {
    return localElectricFieldToStokes(globalToLocalElectricFieldWithBaseConvention(field, forward));
}

ALPAKA_FN_ACC inline Stokes electricFieldToStokes(const ElectricField field, const glm::dvec3 forward, const glm::dvec3 up) {
    return localElectricFieldToStokes(globalToLocalElectricField(field, forward, up));
}

ALPAKA_FN_ACC inline Stokes electricFieldToStokes(const ElectricField field, const glm::dmat3 rotation) {
    return localElectricFieldToStokes(globalToLocalElectricField(field, rotation));
}

}  // namespace rayx::detail::kernel
