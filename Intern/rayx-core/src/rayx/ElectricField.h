#pragma once

#include <array>
#include <complex>

namespace rayx {

/**
 *  Fields are complex amplitudes of e^{i(k.r - omega t)}, transverse to the ray's direction.
 *
 *  LocalElectricField: a source's field in the ray's own frame, first component horizontal (the direction phi grows
 *  in), second vertical. ElectricField: the three components in the frame of the object an event is recorded at.
 */
using LocalElectricField = std::array<std::complex<double>, 2>;
using ElectricField      = std::array<std::complex<double>, 3>;

}  // namespace rayx
