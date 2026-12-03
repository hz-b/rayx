/**
 *  @file
 *  @brief Small kernel helpers. Ported from old/Shader/Utils.h.
 *
 *  The old file marked these RAYX_API. Kernel code is internal, so the export annotation is gone;
 *  nothing outside the library links against them.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <glm.hpp>

#include "rayx/Tracer/Kernel/Constants.h"
#include "rayx/Tracer/Kernel/ElectricField.h"

namespace rayx::detail::kernel {

/**
 *  Converts energy (eV) to wavelength (nm).
 *  @param x energy of a photon in eV. must not be 0
 *  @return wavelength of photon in nm
 */
ALPAKA_FN_ACC inline double energyToWaveLength(const double x) { return INV_NM_TO_EVOLT / x; }

/**
 *  Convert photon wavelength (nm) to energy (eV).
 *  @param waveLength wavelength of photon in nm. must not be 0
 *  @return energy of a photon in eV
 */
ALPAKA_FN_ACC inline double waveLengthToEnergy(const double waveLength) { return INV_NM_TO_EVOLT / waveLength; }

ALPAKA_FN_ACC inline void rayMatrixMult(const glm::dmat4& __restrict m, glm::dvec3& __restrict rayPosition,
                                        glm::dvec3& __restrict rayDirection) {
    rayPosition  = glm::dvec3(m * glm::dvec4(rayPosition, 1));
    rayDirection = glm::dvec3(m * glm::dvec4(rayDirection, 0));
}

ALPAKA_FN_ACC inline void rayMatrixMult(const glm::dmat4& __restrict m, glm::dvec3& __restrict rayPosition,
                                        glm::dvec3& __restrict rayDirection, ElectricField& __restrict rayElectricField) {
    rayPosition      = glm::dvec3(m * glm::dvec4(rayPosition, 1));
    rayDirection     = glm::dvec3(m * glm::dvec4(rayDirection, 0));
    rayElectricField = glm::dmat3(m) * rayElectricField;
}

}  // namespace rayx::detail::kernel
