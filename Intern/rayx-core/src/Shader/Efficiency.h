#pragma once

#include "Constants.h"
#include "ElectricField.h"
#include "Rand.h"

namespace rayx {

struct FresnelCoeffs {
    double s;
    double p;
};

struct ComplexFresnelCoeffs {
    complex::Complex s;
    complex::Complex p;
};

/// calculates the angle in rad, between two unit vectors
RAYX_FN_ACC inline double angleBetweenUnitVectors(glm::dvec3 a, glm::dvec3 b) { return glm::acos(glm::dot(a, b)); }

RAYX_FN_ACC
inline complex::Complex calcRefractAngle(const complex::Complex incidentAngle, const complex::Complex iorI, const complex::Complex iorT) {
    return complex::asin((iorI / iorT) * complex::sin(incidentAngle));
}

RAYX_FN_ACC
inline complex::Complex calcBrewstersAngle(const complex::Complex iorI, const complex::Complex iorT) { return complex::atan(iorT / iorI); }

RAYX_FN_ACC
inline complex::Complex calcCriticalAngle(const complex::Complex iorI, const complex::Complex iorT) { return complex::asin(iorT / iorI); }

RAYX_FN_ACC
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

RAYX_FN_ACC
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

RAYX_FN_ACC
inline FresnelCoeffs calcReflectIntensity(const ComplexFresnelCoeffs reflectAmplitude) {
    const auto s = (reflectAmplitude.s * complex::conj(reflectAmplitude.s)).real();
    const auto p = (reflectAmplitude.p * complex::conj(reflectAmplitude.p)).real();

    return {
        .s = s,
        .p = p,
    };
}

RAYX_FN_ACC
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

RAYX_FN_ACC
inline cmat3 calcJonesMatrix(const ComplexFresnelCoeffs amplitude) {
    return {
        amplitude.s, 0, 0, 0, amplitude.p, 0, 0, 0, 1,
    };
}

RAYX_FN_ACC
inline cmat3 calcPolaririzationMatrix(const glm::dvec3 incidentVec, const glm::dvec3 reflectOrRefractVec, const glm::dvec3 normalVec,
                                      const ComplexFresnelCoeffs amplitude) {
    // TODO: cross product is not numerically stable here, if indicentVec == reflectOrRefractVec
    // we dont need the lenght of the vector resulting from the cross product, but only the direciton.
    // this may could be done by calculation angles instead of a vector.
    // fixing this removes the check in interceptReflect, that specializes for normal incidence
    const auto perpendicular = glm::cross(incidentVec, -normalVec);
    const auto s0 = glm::length(perpendicular) > 1e-12
        ? glm::normalize(perpendicular)
        : forwardVectorToBaseConvention(incidentVec).right;
    const auto s1 = s0;
    const auto p0 = glm::cross(incidentVec, s0);
    const auto p1 = glm::cross(reflectOrRefractVec, s0);

    const auto out = glm::dmat3(s1, p1, reflectOrRefractVec);

    const auto in = glm::dmat3(s0.x, p0.x, incidentVec.x, s0.y, p0.y, incidentVec.y, s0.z, p0.z, incidentVec.z);

    const auto jonesMatrix = calcJonesMatrix(amplitude);

    return out * jonesMatrix * in;
}

RAYX_FN_ACC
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

RAYX_FN_ACC
inline cmat3 calcReflectPolarizationMatrixAtNormalIncidence(const ComplexFresnelCoeffs amplitude) {
    // since no plane of incidence is defined at normal incidence,
    // s and p components are equal and only contain the base reflectivity and a phase shift of 180 degrees
    // here we apply the base reflectivity and phase shift independent of the ray direction to all components
    return {
        amplitude.s, 0, 0, 0, amplitude.s, 0, 0, 0, amplitude.s,
    };
}

// Nevot-Croce attenuation for the interface between two adjoining media.
RAYX_FN_ACC
inline ComplexFresnelCoeffs roughInterface(ComplexFresnelCoeffs reflection,
                                          complex::Complex normalI, complex::Complex normalT,
                                          double wavelength, double roughness) {
    const double waveNumber = 2.0 * PI / wavelength;
    const auto attenuation = complex::exp(-2.0 * waveNumber * waveNumber * normalI * normalT * roughness * roughness);
    return {reflection.s * attenuation, reflection.p * attenuation};
}

// Berechnet die komplexe Reflexionsamplitude für eine einzelne dünne Schicht (ohne Rauigkeit)
RAYX_FN_ACC
inline ComplexFresnelCoeffs computeSingleCoatingReflectance(const complex::Complex incidentAngle, const double wavelength, const double thickness,
                                                            const complex::Complex iorI,  // n0: z. B. Vakuum
                                                            const complex::Complex iorC,  // n1: Beschichtung
                                                            const complex::Complex iorS,  // n2: Substrat
                                                            double roughness = 0, double substrateRoughness = 0
) {
    // Winkel in der Beschichtung und im Substrat
    const auto theta1 = calcRefractAngle(incidentAngle, iorI, iorC);
    const auto theta2 = calcRefractAngle(theta1, iorC, iorS);

    // Fresnel‑Reflexion an beiden Grenzflächen
    auto r01 = calcReflectAmplitude(incidentAngle, theta1, iorI, iorC);
    auto r12 = calcReflectAmplitude(theta1, theta2, iorC, iorS);

    r01 = roughInterface(r01, iorI * complex::cos(incidentAngle), iorC * complex::cos(theta1), wavelength, roughness);
    r12 = roughInterface(r12, iorC * complex::cos(theta1), iorS * complex::cos(theta2), wavelength, substrateRoughness);

    // Phasenverschiebung im Film
    const auto delta = (2.0 * PI / wavelength) * iorC * complex::cos(theta1) * thickness;
    const auto phase = complex::exp(complex::Complex(0.0, 2.0) * delta);

    // Interferenzformel (Parratt für 1 Schicht)
    const auto r_s = (r01.s + r12.s * phase) / (complex::Complex(1.0) + r01.s * r12.s * phase);
    const auto r_p = (r01.p + r12.p * phase) / (complex::Complex(1.0) + r01.p * r12.p * phase);

    return {r_s, r_p};
}

RAYX_FN_ACC
inline ComplexFresnelCoeffs computeMultilayerReflectance(
    const complex::Complex incidentAngle, const double wavelength, int numLayers,
    const double* __restrict thicknesses,    // Längen: numLayers
    const complex::Complex* __restrict iors, // Vacuum, films, substrate
    const double* roughnesses = nullptr, double substrateRoughness = 0
) {
    constexpr int MAX_ANGLES = 1002;  // At most 1000 films plus vacuum and substrate
    complex::Complex thetas[MAX_ANGLES];

    // Einfallswinkel in den einzelnen Schichten
    thetas[0] = incidentAngle;
    for (int i = 1; i <= numLayers + 1; ++i) { thetas[i] = calcRefractAngle(thetas[i - 1], iors[i - 1], iors[i]); }

    // Startwert: Reflexion an Substratgrenze
    ComplexFresnelCoeffs r = calcReflectAmplitude(thetas[numLayers], thetas[numLayers + 1], iors[numLayers], iors[numLayers + 1]);

    r = roughInterface(r, iors[numLayers] * complex::cos(thetas[numLayers]),
                       iors[numLayers + 1] * complex::cos(thetas[numLayers + 1]), wavelength, substrateRoughness);

    // Parratt-Rekursion von unten nach oben
    for (int j = numLayers - 1; j >= 0; --j) {
        const auto delta = (2.0 * PI / wavelength) * iors[j + 1] * complex::cos(thetas[j + 1]) * thicknesses[j];
        const auto phase = complex::exp(complex::Complex(0.0, 2.0) * delta);

        auto r_j = calcReflectAmplitude(thetas[j], thetas[j + 1], iors[j], iors[j + 1]);
        r_j = roughInterface(r_j, iors[j] * complex::cos(thetas[j]), iors[j + 1] * complex::cos(thetas[j + 1]),
                             wavelength, roughnesses ? roughnesses[j] : 0);

        r.s = (r_j.s + r.s * phase) / (complex::Complex(1.0) + r_j.s * r.s * phase);
        r.p = (r_j.p + r.p * phase) / (complex::Complex(1.0) + r_j.p * r.p * phase);
    }

    return r;
}

RAYX_FN_ACC
inline ElectricField interceptReflect(const ElectricField incidentElectricField, const glm::dvec3 incidentVec, const glm::dvec3 reflectVec,
                                      const glm::dvec3 normalVec, const complex::Complex iorI, const complex::Complex iorT,
                                      double roughness = 0, double wavelength = 1) {
    const auto incidentAngle = complex::Complex(angleBetweenUnitVectors(incidentVec, -normalVec), 0);
    const auto refractAngle  = calcRefractAngle(incidentAngle, iorI, iorT);

    const auto reflectAmplitude = roughInterface(calcReflectAmplitude(incidentAngle, refractAngle, iorI, iorT),
        iorI * complex::cos(incidentAngle), iorT * complex::cos(refractAngle), wavelength, roughness);

    // TODO: make this more robust
    const auto isNormalIncidence         = incidentVec == -normalVec;
    const auto reflectPolarizationMatrix = isNormalIncidence ? calcReflectPolarizationMatrixAtNormalIncidence(reflectAmplitude)
                                                             : calcPolaririzationMatrix(incidentVec, reflectVec, normalVec, reflectAmplitude);

    const auto reflectElectricField = reflectPolarizationMatrix * incidentElectricField;
    return reflectElectricField;
}

RAYX_FN_ACC
inline ElectricField interceptReflectCrystal(const ElectricField incidentElectricField, const glm::dvec3 incidentVec, const glm::dvec3 reflectVec,
                                             const glm::dvec3 normalVec, ComplexFresnelCoeffs reflectAmplitude) {
    // TODO: make this more robust
    const auto reflectPolarizationMatrix = calcPolaririzationMatrix(incidentVec, reflectVec, normalVec, reflectAmplitude);

    const auto reflectElectricField = reflectPolarizationMatrix * incidentElectricField;
    return reflectElectricField;
}

RAYX_FN_ACC
inline ElectricField interceptFoil(const ElectricField incidentElectricField, const glm::dvec3 incidentVec, const glm::dvec3 normalVec,
                                   ComplexFresnelCoeffs transCoeffs) {
    // TODO: make this more robust
    const auto transmittPolarizationMatrix = calcPolaririzationMatrixFoil(incidentVec, normalVec, transCoeffs);

    const auto transmittElectricField = transmittPolarizationMatrix * incidentElectricField;
    return transmittElectricField;
}

}  // namespace rayx
