#pragma once

#include <array>
#include <complex>

namespace rayx {

using LocalElectricField = std::array<std::complex<double>, 2>;
using ElectricField      = std::array<std::complex<double>, 3>;

/*
 *  Stokes vectors and the conversion from global to local electric field. Nothing in the kernel
 *  uses them, so they are kept here, inactive, until we decide whether rayx offers them to users or
 *  leaves polarization analysis to third party libraries.
 *
 *  The code is written against the kernel types (cvec2/cvec3 over alpaka::Complex, complex::abs,
 *  ALPAKA_FN_ACC) and has to be rewritten against the public std::complex types above before it
 *  can be enabled. localToGlobalElectricField and the rotation helpers it builds on stay in
 *  Tracer/Kernel/ElectricField.h, because ray generation needs them.
 */

// using Stokes             = glm::dvec4;
//
// ALPAKA_FN_ACC inline double intensity(const Stokes stokes) { return stokes.x; }
//
// ALPAKA_FN_ACC inline double degreeOfPolarization(const Stokes stokes) {
//     return glm::length(glm::dvec3(stokes.y, stokes.z, stokes.w)) / stokes.x;
// }
//
// //////////////////////////////////////////////////////////////
// // conversion from global to local electric field
// //////////////////////////////////////////////////////////////
//
// // the returned local field drops the forward component, which is why a cvec3 narrows to a cvec2 here
// ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricFieldWithBaseConvention(const ElectricField field, const glm::dvec3 forward) {
//     return glm::transpose(rotationMatrixWithBaseConvention(forward)) * field;
// }
//
// ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricField(const ElectricField field, const glm::dvec3 forward, const glm::dvec3 up) {
//     return glm::transpose(rotationMatrix(forward, up)) * field;
// }
//
// /// unlike the overloads above, this one does not transpose -- pass the already inverted rotation
// ALPAKA_FN_ACC inline LocalElectricField globalToLocalElectricField(const ElectricField field, const glm::dmat3 rotation) {
//     return rotation * field;
// }
//
// //////////////////////////////////////////////////////////////
// // conversion between Stokes and electric field
// //////////////////////////////////////////////////////////////
//
// ALPAKA_FN_ACC inline Stokes localElectricFieldToStokes(const LocalElectricField field) {
//     const auto mag   = complex::abs(field);
//     const auto theta = complex::arg(field);
//
//     return Stokes(mag.x * mag.x + mag.y * mag.y, mag.x * mag.x - mag.y * mag.y, 2.0 * mag.x * mag.y * glm::cos(theta.x - theta.y),
//                   2.0 * mag.x * mag.y * glm::sin(theta.x - theta.y));
// }
//
// /**
//  *  A single coherent field can only represent fully polarized light, so this inverts
//  *  localElectricFieldToStokes only when I^2 == Q^2 + U^2 + V^2. For a partially polarized Stokes
//  *  vector the round trip returns U and V rescaled to full polarization, keeping I and Q.
//  */
// ALPAKA_FN_ACC inline LocalElectricField stokesToLocalElectricField(const Stokes stokes) {
//     const auto x_real  = glm::sqrt((stokes.x + stokes.y) / 2.0);
//     const auto y_mag   = glm::sqrt((stokes.x - stokes.y) / 2.0);
//     const auto y_theta = -1.0 * glm::atan(stokes.w, stokes.z);
//     const auto y       = complex::polar(y_mag, y_theta);
//     return LocalElectricField({x_real, 0}, y);
// }
//
// ALPAKA_FN_ACC inline ElectricField stokesToElectricFieldWithBaseConvention(const Stokes stokes, const glm::dvec3 forward) {
//     return localToGlobalElectricFieldWithBaseConvention(stokesToLocalElectricField(stokes), forward);
// }
//
// ALPAKA_FN_ACC inline ElectricField stokesToElectricField(const Stokes stokes, const glm::dvec3 forward, const glm::dvec3 up) {
//     return localToGlobalElectricField(stokesToLocalElectricField(stokes), forward, up);
// }
//
// ALPAKA_FN_ACC inline ElectricField stokesToElectricField(const Stokes stokes, const glm::dmat3 rotation) {
//     return rotation * ElectricField(stokesToLocalElectricField(stokes), complex::Complex{0, 0});
// }
//
// ALPAKA_FN_ACC inline Stokes electricFieldToStokesWithBaseConvention(const ElectricField field, const glm::dvec3 forward) {
//     return localElectricFieldToStokes(globalToLocalElectricFieldWithBaseConvention(field, forward));
// }
//
// ALPAKA_FN_ACC inline Stokes electricFieldToStokes(const ElectricField field, const glm::dvec3 forward, const glm::dvec3 up) {
//     return localElectricFieldToStokes(globalToLocalElectricField(field, forward, up));
// }
//
// ALPAKA_FN_ACC inline Stokes electricFieldToStokes(const ElectricField field, const glm::dmat3 rotation) {
//     return localElectricFieldToStokes(globalToLocalElectricField(field, rotation));
// }

}  // namespace rayx
