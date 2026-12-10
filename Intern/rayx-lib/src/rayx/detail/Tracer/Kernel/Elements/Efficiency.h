/**
 *  @file
 *  @brief Fresnel coefficients, the reflectance and transmittance of a stack of layers, and the polarization matrices
 *  that apply them to the electric field.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <cmath>
#include <glm/glm.hpp>

#include "rayx/detail/Tracer/Kernel/Complex.h"
#include "rayx/detail/Tracer/Kernel/Constants.h"
#include "rayx/detail/Tracer/Kernel/ElectricField.h"

namespace rayx::detail::kernel {

struct FresnelCoeffs {
    double s;
    double p;
};

struct ComplexFresnelCoeffs {
    complex::Complex s;
    complex::Complex p;
};

/// calculates the angle in rad, between two unit vectors
ALPAKA_FN_ACC inline double angleBetweenUnitVectors(glm::dvec3 a, glm::dvec3 b) { return glm::acos(glm::dot(a, b)); }

ALPAKA_FN_ACC
inline complex::Complex calcRefractAngle(const complex::Complex incidentAngle, const complex::Complex iorI, const complex::Complex iorT) {
    return complex::asin((iorI / iorT) * complex::sin(incidentAngle));
}

ALPAKA_FN_ACC
inline complex::Complex calcBrewstersAngle(const complex::Complex iorI, const complex::Complex iorT) { return complex::atan(iorT / iorI); }

ALPAKA_FN_ACC
inline complex::Complex calcCriticalAngle(const complex::Complex iorI, const complex::Complex iorT) { return complex::asin(iorT / iorI); }

ALPAKA_FN_ACC
inline ComplexFresnelCoeffs calcReflectAmplitude(const complex::Complex incidentAngle, const complex::Complex refractAngle,
                                                 const complex::Complex iorI, const complex::Complex iorT) {
    const auto cos_i = complex::cos(incidentAngle);
    const auto cos_t = complex::cos(refractAngle);

    const auto s = (iorI * cos_i - iorT * cos_t) / (iorI * cos_i + iorT * cos_t);
    const auto p = (iorT * cos_i - iorI * cos_t) / (iorT * cos_i + iorI * cos_t);

    return {
        .s = s,
        .p = p,
    };
}

ALPAKA_FN_ACC
inline ComplexFresnelCoeffs calcRefractAmplitude(const complex::Complex incidentAngle, const complex::Complex refractAngle,
                                                 const complex::Complex iorI, const complex::Complex iorT) {
    const auto cos_i = complex::cos(incidentAngle);
    const auto cos_t = complex::cos(refractAngle);

    const auto s = (2.0 * iorI * cos_i) / (iorI * cos_i + iorT * cos_t);
    const auto p = (2.0 * iorI * cos_i) / (iorT * cos_i + iorI * cos_t);

    return {
        .s = s,
        .p = p,
    };
}

ALPAKA_FN_ACC
inline FresnelCoeffs calcReflectIntensity(const ComplexFresnelCoeffs reflectAmplitude) {
    const auto s = (reflectAmplitude.s * complex::conj(reflectAmplitude.s)).real();
    const auto p = (reflectAmplitude.p * complex::conj(reflectAmplitude.p)).real();

    return {
        .s = s,
        .p = p,
    };
}

ALPAKA_FN_ACC
inline FresnelCoeffs calcRefractIntensity(const ComplexFresnelCoeffs refract_amplitude, const complex::Complex incidentAngle,
                                          const complex::Complex refractAngle, const complex::Complex iorI, const complex::Complex iorT) {
    const auto r = ((iorT * complex::cos(refractAngle)) / (iorI * complex::cos(incidentAngle))).real();

    const auto s = r * (refract_amplitude.s * complex::conj(refract_amplitude.s)).real();
    const auto p = r * (refract_amplitude.p * complex::conj(refract_amplitude.p)).real();

    return {
        .s = s,
        .p = p,
    };
}

ALPAKA_FN_ACC
inline cmat3 calcJonesMatrix(const ComplexFresnelCoeffs amplitude) {
    return {
        amplitude.s, 0, 0, 0, amplitude.p, 0, 0, 0, 1,
    };
}

ALPAKA_FN_ACC
inline cmat3 calcPolaririzationMatrix(const glm::dvec3 incidentVec, const glm::dvec3 reflectOrRefractVec, const glm::dvec3 normalVec,
                                      const ComplexFresnelCoeffs amplitude) {
    // TODO: cross product is not numerically stable here, if indicentVec == reflectOrRefractVec
    // we dont need the lenght of the vector resulting from the cross product, but only the direciton.
    // this may could be done by calculation angles instead of a vector.
    // fixing this removes the check in behaveMirror, that specializes for normal incidence
    glm::dvec3 s0;
    if (incidentVec == glm::dvec3(0.0, 0.0, 1.0)) {
        s0 = glm::dvec3(1.0, 0.0, 0.0);  // beliebig orthogonal zu (0,0,-1)
    } else {
        s0 = glm::normalize(glm::cross(incidentVec, -normalVec));
    }
    const auto s1 = s0;
    const auto p0 = glm::cross(incidentVec, s0);
    const auto p1 = glm::cross(reflectOrRefractVec, s0);

    const auto out = glm::dmat3(s1, p1, reflectOrRefractVec);

    const auto in = glm::dmat3(s0.x, p0.x, incidentVec.x, s0.y, p0.y, incidentVec.y, s0.z, p0.z, incidentVec.z);

    const auto jonesMatrix = calcJonesMatrix(amplitude);

    return out * jonesMatrix * in;
}

ALPAKA_FN_ACC
inline cmat3 calcPolaririzationMatrixFoil(const glm::dvec3 incidentVec, const glm::dvec3 normalVec, const ComplexFresnelCoeffs amplitude) {
    glm::dvec3 s0;
    if (glm::length(glm::cross(incidentVec, normalVec)) < 1e-10) {
        if (std::abs(incidentVec.x) > 1e-6) {
            s0 = glm::normalize(glm::dvec3(-incidentVec.y, incidentVec.x, 0.0));
        } else {
            s0 = glm::normalize(glm::dvec3(0.0, -incidentVec.z, incidentVec.y));
        }
    } else {
        s0 = glm::normalize(glm::cross(incidentVec, normalVec));
    }

    const glm::dvec3 p0 = glm::normalize(glm::cross(incidentVec, s0));

    const glm::dmat3 in = glm::dmat3(s0.x, p0.x, incidentVec.x, s0.y, p0.y, incidentVec.y, s0.z, p0.z, incidentVec.z);

    const cmat3 jonesMatrix = calcJonesMatrix(amplitude);

    const glm::dmat3 out = glm::transpose(in);

    return out * jonesMatrix * in;
}

ALPAKA_FN_ACC
inline cmat3 calcReflectPolarizationMatrixAtNormalIncidence(const ComplexFresnelCoeffs amplitude) {
    // since no plane of incidence is defined at normal incidence,
    // s and p components are equal and only contain the base reflectivity and a phase shift of 180 degrees
    // here we apply the base reflectivity and phase shift independent of the ray direction to all components
    return {
        amplitude.s, 0, 0, 0, amplitude.s, 0, 0, 0, amplitude.s,
    };
}

/**
 *  The component of the wave vector along the surface normal, in a medium of index `ior` where the wave makes the
 *  angle `theta` with the normal: k_z = (2 pi / wavelength) n cos theta. Complex in an absorbing medium. In 1/nm, as
 *  `wavelength` is in nm.
 */
ALPAKA_FN_ACC
inline complex::Complex normalWaveNumber(const complex::Complex theta, const complex::Complex ior, const double wavelength) {
    return (2.0 * PI / wavelength) * ior * complex::cos(theta);
}

/**
 *  The phase a wave picks up crossing a layer once along its normal: exp(i k_z d), with k_z in the layer and `thickness`
 *  d in nm, as `wavelength`.
 */
ALPAKA_FN_ACC
inline complex::Complex layerPhase(const complex::Complex thetaLayer, const complex::Complex iorLayer, const double thickness,
                                   const double wavelength) {
    return complex::exp(complex::Complex(0.0, 1.0) * (normalWaveNumber(thetaLayer, iorLayer, wavelength) * thickness));
}

/// the phase of the way down through a layer and back up, exp(2 i k_z d); one exp, where squaring `layerPhase` takes two steps
ALPAKA_FN_ACC
inline complex::Complex layerRoundTrip(const complex::Complex thetaLayer, const complex::Complex iorLayer, const double thickness,
                                       const double wavelength) {
    return complex::exp(complex::Complex(0.0, 2.0) * (normalWaveNumber(thetaLayer, iorLayer, wavelength) * thickness));
}

/**
 *  The reflection amplitude of a layer and everything under it, seen from above the layer (Parratt):
 *      r = (r_top + r_below e^{2 i k_z d}) / (1 + r_top r_below e^{2 i k_z d}).
 *  `top` is the amplitude of the layer's upper interface, `below` the reflection amplitude of everything under the
 *  layer at its lower interface, and `roundTrip` the phase e^{2 i k_z d} of the way down through the layer and back.
 */
ALPAKA_FN_ACC
inline complex::Complex reflectThroughLayer(const complex::Complex top, const complex::Complex below, const complex::Complex roundTrip) {
    return (top + below * roundTrip) / (complex::Complex(1.0) + top * below * roundTrip);
}

/**
 *  One step of a reflection stack, taken from the bottom up: `below` is the reflection amplitude of everything under a
 *  layer, `top` the reflection amplitude of the layer's upper interface, and `roundTrip` the layer's `layerRoundTrip`.
 *  Returns the reflection amplitude at the layer's upper interface.
 */
ALPAKA_FN_ACC
inline ComplexFresnelCoeffs reflectStep(const ComplexFresnelCoeffs below, const ComplexFresnelCoeffs top, const complex::Complex roundTrip) {
    return {
        .s = reflectThroughLayer(top.s, below.s, roundTrip),
        .p = reflectThroughLayer(top.p, below.p, roundTrip),
    };
}

/// the reflection and transmission amplitude of a stack, for a wave coming from above
struct StackAmplitudes {
    ComplexFresnelCoeffs r;
    ComplexFresnelCoeffs t;
};

/**
 *  The transmission amplitude of a layer and everything under it, for a wave coming from above (Airy):
 *      t = t_top t_below e^{i k_z d} / (1 + r_top r_below e^{2 i k_z d}).
 *  The arguments are those of `reflectThroughLayer`, with the transmission amplitudes `topT` of the upper interface
 *  and `belowT` of everything under the layer, and the `phase` e^{i k_z d} of one crossing.
 */
ALPAKA_FN_ACC
inline complex::Complex transmitThroughLayer(const complex::Complex topR, const complex::Complex topT, const complex::Complex belowR,
                                             const complex::Complex belowT, const complex::Complex phase, const complex::Complex roundTrip) {
    return topT * belowT * phase / (complex::Complex(1.0) + topR * belowR * roundTrip);
}

/**
 *  One step of a transmission stack, taken from the bottom up, as `reflectStep` but carrying the transmission too.
 *  `below` holds the amplitudes of everything under the layer, `topR` and `topT` those of the layer's upper interface,
 *  and `phase` the layer's `layerPhase`.
 */
ALPAKA_FN_ACC
inline StackAmplitudes transmitStep(const StackAmplitudes below, const ComplexFresnelCoeffs topR, const ComplexFresnelCoeffs topT,
                                    const complex::Complex phase) {
    const auto roundTrip = phase * phase;
    return {
        .r =
            {
                .s = reflectThroughLayer(topR.s, below.r.s, roundTrip),
                .p = reflectThroughLayer(topR.p, below.r.p, roundTrip),
            },
        .t =
            {
                .s = transmitThroughLayer(topR.s, topT.s, below.r.s, below.t.s, phase, roundTrip),
                .p = transmitThroughLayer(topR.p, topT.p, below.r.p, below.t.p, phase, roundTrip),
            },
    };
}

ALPAKA_FN_ACC
inline ElectricField interceptReflectCrystal(const ElectricField incidentElectricField, const glm::dvec3 incidentVec, const glm::dvec3 reflectVec,
                                             const glm::dvec3 normalVec, ComplexFresnelCoeffs reflectAmplitude) {
    // TODO: make this more robust
    const auto reflectPolarizationMatrix = calcPolaririzationMatrix(incidentVec, reflectVec, normalVec, reflectAmplitude);

    const auto reflectElectricField = reflectPolarizationMatrix * incidentElectricField;
    return reflectElectricField;
}

ALPAKA_FN_ACC
inline ElectricField interceptFoil(const ElectricField incidentElectricField, const glm::dvec3 incidentVec, const glm::dvec3 normalVec,
                                   ComplexFresnelCoeffs transCoeffs) {
    // TODO: make this more robust
    const auto transmittPolarizationMatrix = calcPolaririzationMatrixFoil(incidentVec, normalVec, transCoeffs);

    const auto transmittElectricField = transmittPolarizationMatrix * incidentElectricField;
    return transmittElectricField;
}

}  // namespace rayx::detail::kernel
