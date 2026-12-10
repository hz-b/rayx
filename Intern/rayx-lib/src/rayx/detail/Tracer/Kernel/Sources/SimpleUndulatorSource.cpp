#include "rayx/detail/Tracer/Kernel/Sources/SimpleUndulatorSource.h"

#include <cmath>
#include <glm/glm.hpp>
#include <utility>

#include "rayx/detail/Tracer/Kernel/Constants.h"
#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "rayx/detail/Tracer/Kernel/EventType.h"
#include "rayx/detail/Tracer/Kernel/Sources/Bits.h"
#include "rayx/detail/Tracer/Kernel/Utils.h"

namespace rayx::detail::kernel {

namespace {

/// the size of the undulator's own radiation [um], for a photon wavelength [nm] and an undulator length [m]
double undulatorSigma(const model_ir::UndulatorSigmaType sigmaType, const double photonWaveLength, const double undulatorLength) {
    switch (sigmaType) {
        case model_ir::UndulatorSigmaType::Standard:
            return std::sqrt(2 * photonWaveLength / 1000 * undulatorLength * 1000000) / (2 * PI);
        case model_ir::UndulatorSigmaType::Accurate:
            return 3.0 / (4 * PI) * std::sqrt(photonWaveLength / 1000 * undulatorLength * 1000000);
    }
    return 0.0;
}

/// the divergence of the undulator's own radiation [urad], for a photon wavelength [nm] and an undulator length [m]
double undulatorSigmaS(const model_ir::UndulatorSigmaType sigmaType, const double photonWaveLength, const double undulatorLength) {
    switch (sigmaType) {
        case model_ir::UndulatorSigmaType::Standard:
            return std::sqrt(photonWaveLength * 1000 / (2 * undulatorLength));
        case model_ir::UndulatorSigmaType::Accurate:
            return 0.53 * std::sqrt(photonWaveLength * 1000 / undulatorLength);
    }
    return 0.0;
}

/// the electron beam's size or divergence and the radiation's, added in quadrature
double quadratureSum(const double electron, const double radiation) { return std::sqrt(electron * electron + radiation * radiation); }

}  // namespace

model_core::SimpleUndulatorSource toCoreSimpleUndulatorSource(const model_ir::SimpleUndulatorSource& source) {
    const auto photonWaveLength = energyToWaveLength(source.photonEnergy);
    const auto sigma            = undulatorSigma(source.undulatorSigmaType, photonWaveLength, source.undulatorLength);
    const auto sigmaS           = undulatorSigmaS(source.undulatorSigmaType, photonWaveLength, source.undulatorLength);

    return model_core::SimpleUndulatorSource{
        .width                = quadratureSum(source.electronSigmaX, sigma) / 1000,  // um -> mm
        .height               = quadratureSum(source.electronSigmaY, sigma) / 1000,  // um -> mm
        .depth                = source.depth,
        .horizontalDivergence = quadratureSum(source.electronSigmaXs, sigmaS) / 1e6,  // urad -> rad
        .verticalDivergence   = quadratureSum(source.electronSigmaYs, sigmaS) / 1e6,  // urad -> rad
        .photonEnergy         = source.photonEnergy,
        .polarization         = source.polarization,
    };
}

ALPAKA_FN_ACC Ray genRay(const int rayPathIndex, const int objectId, const model_core::SimpleUndulatorSource& __restrict source,
                         Rng& __restrict rng) {
    // NOTE: changing call order breaks rng determinism
    const auto x   = rng.nextDoubleNormal(0.0, source.width);
    const auto y   = rng.nextDoubleNormal(0.0, source.height);
    const auto z   = rng.nextDouble(-0.5, 0.5) * source.depth;
    const auto phi = rng.nextDoubleNormal(0.0, source.horizontalDivergence);
    const auto psi = rng.nextDoubleNormal(0.0, source.verticalDivergence);

    const auto pos   = glm::dvec3(x, y, z);
    const auto frame = frameFromAngles(phi, psi);
    const auto dir   = frame[2];
    const auto pol   = localToGlobalElectricField(LocalElectricField(source.polarization[0], source.polarization[1]), frame);
    return Ray{pos,      dir,      source.photonEnergy, 0.0, pol, std::move(rng), rayPathIndex, SOURCE_PATH_EVENT_ID, 0,
               objectId, objectId, EventType::Emitted};
}

}  // namespace rayx::detail::kernel
