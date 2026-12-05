#pragma once

#include <array>
#include <complex>

namespace rayx {

using LocalElectricField = std::array<std::complex<double>, 2>;
using ElectricField      = std::array<std::complex<double>, 3>;

}  // namespace rayx
