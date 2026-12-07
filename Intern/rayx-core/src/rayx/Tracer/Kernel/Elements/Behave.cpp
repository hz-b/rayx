#include "rayx/Tracer/Kernel/Elements/Behave.h"

#include <cmath>
#include <type_traits>
#include <variant>

#include "rayx/Tracer/Kernel/Elements/AreaFns.h"
#include "rayx/Tracer/Kernel/Elements/Crystal.h"
#include "rayx/Tracer/Kernel/Elements/Diffraction.h"
#include "rayx/Tracer/Kernel/Elements/Efficiency.h"
#include "rayx/Tracer/Kernel/Elements/LineDensity.h"
#include "rayx/Tracer/Kernel/Elements/Refrac.h"
#include "rayx/Tracer/Kernel/Elements/RefractiveIndex.h"
#include "rayx/Tracer/Kernel/Elements/SphericalCoords.h"
#include "rayx/Tracer/Kernel/EventType.h"
#include "rayx/Tracer/Kernel/Rng.h"
#include "rayx/Tracer/Kernel/Throw.h"
#include "rayx/Tracer/Kernel/Utils.h"

namespace rayx::detail::kernel {

namespace {

static_assert(std::variant_size_v<model_core::DiffractiveArea> == 2, "toArea and behaveSlit handle every DiffractiveArea alternative");

ALPAKA_FN_ACC model_core::Area toArea(const model_core::DiffractiveArea& __restrict area) {
    if (const auto* rect = std::get_if<model_core::RectArea>(&area)) return *rect;
    return *std::get_if<model_core::EllipseArea>(&area);
}

}  // namespace

ALPAKA_FN_ACC
void behaveCrystal(Ray& __restrict ray, const model_core::CrystalBehavior& __restrict crystal, const CollisionPoint& __restrict col) {
    double theta0    = getTheta(ray.direction, col.normal, crystal.offsetAngle);
    double bragg     = getBraggAngle(ray.energy, crystal.dSpacing2);
    double asymmetry = -getAsymmetryFactor(bragg, crystal.offsetAngle);

    double polFactorS = 1.0;
    double polFactorP = std::fabs(cos(2 * bragg));

    double wavelength = energyToWaveLength(ray.energy);
    double gamma      = getDiffractionPrefactor(wavelength, crystal.unitCellVolume);

    auto etaS = computeEta(theta0, bragg, asymmetry, crystal.structureFactorReFH, crystal.structureFactorImFH, crystal.structureFactorReFHC,
                           crystal.structureFactorImFHC, crystal.structureFactorReF0, crystal.structureFactorImF0, polFactorS, gamma);

    auto etaP = computeEta(theta0, bragg, asymmetry, crystal.structureFactorReFH, crystal.structureFactorImFH, crystal.structureFactorReFHC,
                           crystal.structureFactorImFHC, crystal.structureFactorReF0, crystal.structureFactorImF0, polFactorP, gamma);

    auto RS = computeR(etaS, crystal.structureFactorReFH, crystal.structureFactorImFH, crystal.structureFactorReFHC, crystal.structureFactorImFHC);
    auto RP = computeR(etaP, crystal.structureFactorReFH, crystal.structureFactorImFH, crystal.structureFactorReFHC, crystal.structureFactorImFHC);

    const auto incident_vec = ray.direction;
    const auto reflect_vec  = glm::reflect(incident_vec, col.normal);
    ray.direction           = reflect_vec;

    ComplexFresnelCoeffs fresnelCoeff = {RS, RP};

    const auto reflect_field = interceptReflectCrystal(ray.electric_field, incident_vec, reflect_vec, col.normal, fresnelCoeff);
    ray.electric_field       = reflect_field;
    ray.order                = 0;
}

// Implementation based on dynamical diffraction theory from:
// Batterman, B. W., & Cole, H. (1964). "Dynamical Diffraction of X Rays by Perfect Crystals".
// Reviews of Modern Physics, 36(3), 681-717. https://doi.org/10.1103/RevModPhys.36.681
ALPAKA_FN_ACC
void behaveSlit(Ray& __restrict ray, const model_core::SlitBehavior& __restrict slit) {
    // slit lies in x-y plane instead of x-z plane as other elements
    const auto& openingArea = slit.slitArea;
    bool withinOpening      = inArea(toArea(openingArea), ray.position.x, ray.position.z);
    bool withinBeamstop     = slit.hasBeamstop && inArea(toArea(slit.beamstopArea), ray.position.x, ray.position.z);

    if (!withinOpening || withinBeamstop) {
        terminateRay(ray.event_type, EventType::Absorbed);
        return;
    }

    double phi;
    double psi;
    directionToSphericalCoords(ray.direction, phi, psi);

    double dPhi       = 0;
    double dPsi       = 0;
    double wavelength = energyToWaveLength(ray.energy);

    // this was previously called "diffraction"
    if (wavelength > 0) {
        if (const auto* rect = std::get_if<model_core::RectArea>(&openingArea)) {
            fraun_diff(rect->width, wavelength, dPhi, ray.rng);
            fraun_diff(rect->height, wavelength, dPsi, ray.rng);
        } else if (const auto* ellipse = std::get_if<model_core::EllipseArea>(&openingArea)) {
            bessel_diff(ellipse->verticalDiameter, wavelength, dPhi, dPsi, ray.rng);
        }
    }

    phi += dPhi;
    psi += dPsi;

    const auto incident = ray.direction;
    sphericalCoordsToDirection(phi, psi, ray.direction);
    ray.electric_field = rotateFieldWithDirection(ray.electric_field, incident, ray.direction);

    ray.order = 0;
}

ALPAKA_FN_ACC
void behaveRZP(Ray& __restrict ray, const model_core::RzpBehavior& __restrict rzp, const CollisionPoint& __restrict col) {
    double WL            = energyToWaveLength(ray.energy);
    double Ord           = rzp.orderOfDiffraction;
    int additional_order = int(rzp.additionalOrder);

    // calculate the RZP line density for the position of the intersection on the RZP
    double DX, DZ;
    RZPLineDensity(ray.position, col.normal, rzp, DX, DZ);

    // if additional zero order should be behaved, approx. half of the rays are randomly chosen to be behaved in order 0 (= ordinary reflection)
    // instead of the given order
    if (additional_order == 1 && ray.rng.nextDouble() > 0.5) Ord = 0;

    // only 2D case, not 2 1D gratings with 90 degree rotation as in old RAY
    double az           = WL * DZ * Ord * 1e-6;
    double ax           = WL * DX * Ord * 1e-6;
    const auto incident = ray.direction;
    refrac2D(ray, col.normal, az, ax);
    if (!isRayTerminated(ray.event_type)) ray.electric_field = rotateFieldWithDirection(ray.electric_field, incident, ray.direction);

    ray.order = static_cast<int>(Ord);
}

ALPAKA_FN_ACC
void behaveGrating(Ray& __restrict ray, const model_core::GratingBehavior& __restrict grating, const CollisionPoint& __restrict col) {
    double WL                 = energyToWaveLength(ray.energy);
    double lineDensity        = grating.lineDensity;
    double orderOfDiffraction = grating.orderOfDiffraction;

    // adjusted linedensity = WL * default_linedensity * order * 1e-06
    double adjustedLinedensity = vlsGrating(lineDensity, col.normal, ray.position.z, grating.vls.data()) * WL * orderOfDiffraction * 1e-06;
    ray.order                  = static_cast<int>(orderOfDiffraction);
    // no additional zero order here?

    // refraction
    const auto incident = ray.direction;
    refrac2D(ray, col.normal, adjustedLinedensity, 0);
    if (!isRayTerminated(ray.event_type)) ray.electric_field = rotateFieldWithDirection(ray.electric_field, incident, ray.direction);
}

/**
 *  The layers of `mirror.coating` are ordered from the top (the side facing vacuum) down to the
 *  substrate. The reflection amplitude is Parratt's recursion from the substrate up: the reflection
 *  at the substrate's surface, then one `reflectStep` per layer. A bare substrate takes no step.
 *
 *  Head on there is no plane of incidence, s and p are the same, and the amplitude applies to the
 *  whole transverse field.
 */
ALPAKA_FN_ACC
void behaveMirror(Ray& __restrict ray, const model_core::MirrorBehavior& __restrict mirror, const CollisionPoint& __restrict col,
                  const model_core::MaterialTable& __restrict materials) {
    // calculate the new direction after the reflection
    const auto incident_vec = ray.direction;
    const auto reflect_vec  = glm::reflect(incident_vec, col.normal);
    ray.direction           = reflect_vec;

    const auto& coating = mirror.coating;
    const int numLayers = coating.numLayers;

    constexpr int vacuum_material        = -1;
    const complex::Complex vacuum_ior    = getRefractiveIndex(ray.energy, vacuum_material, materials);
    const complex::Complex substrate_ior = getRefractiveIndex(ray.energy, mirror.substrate, materials);

    const auto incidentAngle = complex::Complex(angleBetweenUnitVectors(-incident_vec, col.normal), 0.0);
    const double wavelength  = energyToWaveLength(ray.energy);

    // walk the stack from the substrate up, keeping only the current medium. Snell's law gives the angle in any
    // medium straight from the incident angle, so no medium needs the one below it. The medium on top of the
    // substrate is the lowest layer, or the vacuum for a bare substrate.
    auto ior   = vacuum_ior;
    auto theta = incidentAngle;
    if (numLayers > 0) {
        ior   = getRefractiveIndex(ray.energy, coating.layers[numLayers - 1].material, materials);
        theta = calcRefractAngle(incidentAngle, vacuum_ior, ior);
    }
    const auto substrateTheta = calcRefractAngle(incidentAngle, vacuum_ior, substrate_ior);

    auto amplitude = calcReflectAmplitude(theta, substrateTheta, ior, substrate_ior);
    for (int j = numLayers - 1; j >= 0; --j) {
        auto iorAbove   = vacuum_ior;
        auto thetaAbove = incidentAngle;
        if (j > 0) {
            iorAbove   = getRefractiveIndex(ray.energy, coating.layers[j - 1].material, materials);
            thetaAbove = calcRefractAngle(incidentAngle, vacuum_ior, iorAbove);
        }

        const auto& layer = coating.layers[j];
        const auto top    = calcReflectAmplitude(thetaAbove, theta, iorAbove, ior);
        amplitude         = reflectStep(amplitude, top, layerRoundTrip(theta, ior, layer.thickness, wavelength));

        ior   = iorAbove;
        theta = thetaAbove;
    }

    // TODO: make this more robust
    const auto isNormalIncidence = incident_vec == -col.normal;
    const auto polmat            = isNormalIncidence ? calcReflectPolarizationMatrixAtNormalIncidence(amplitude)
                                                     : calcPolaririzationMatrix(incident_vec, reflect_vec, col.normal, amplitude);

    ray.electric_field = polmat * ray.electric_field;
    ray.order          = 0;
}

/**
 *  A foil is the stack vacuum | `foil.coating` | substrate | vacuum, with the coating's layers ordered from the side
 *  the ray enters down to the substrate. The transmission amplitude is the recursion of `transmitStep` from the back
 *  up: the substrate's back surface, then the substrate as a layer of `foil.substrateThickness`, then one step per
 *  coating layer.
 *
 *  Transmission is reciprocal, so a ray from either face sees the stack in the same order (see
 *  model_api::FoilBehavior): the angle is taken to the normal on the side the ray comes from.
 */
ALPAKA_FN_ACC
void behaveFoil(Ray& __restrict ray, const model_core::FoilBehavior& __restrict foil, const CollisionPoint& __restrict col,
                const model_core::MaterialTable& __restrict materials) {
    const auto& coating = foil.coating;
    const int numLayers = coating.numLayers;

    constexpr int vacuum_material        = -1;
    const complex::Complex vacuum_ior    = getRefractiveIndex(ray.energy, vacuum_material, materials);
    const complex::Complex substrate_ior = getRefractiveIndex(ray.energy, foil.substrate, materials);

    double angle = glm::acos(glm::abs(glm::dot(ray.direction, col.normal)));  // in rad, to the normal on the side the ray comes from

#if !defined(RAYX_CUDA_ENABLED)
    // std::isnan is not tagged as device function, when compiling with nvcc
    using std::isnan;
#endif

    if (isnan(angle) || angle == 0) angle = 1e-8;
    const auto incidentAngle = complex::Complex(angle, 0);
    const double wavelength  = energyToWaveLength(ray.energy);

    // the back surface: from the substrate out into the vacuum, which leaves at the incident angle
    const auto substrateTheta = calcRefractAngle(incidentAngle, vacuum_ior, substrate_ior);
    auto amplitudes           = StackAmplitudes{
                  .r = calcReflectAmplitude(substrateTheta, incidentAngle, substrate_ior, vacuum_ior),
                  .t = calcRefractAmplitude(substrateTheta, incidentAngle, substrate_ior, vacuum_ior),
    };

    // walk up from the substrate as on a mirror, the substrate now being a layer of its own
    auto ior       = substrate_ior;
    auto theta     = substrateTheta;
    auto thickness = foil.substrateThickness;
    for (int j = numLayers; j >= 0; --j) {
        auto iorAbove   = vacuum_ior;
        auto thetaAbove = incidentAngle;
        if (j > 0) {
            iorAbove   = getRefractiveIndex(ray.energy, coating.layers[j - 1].material, materials);
            thetaAbove = calcRefractAngle(incidentAngle, vacuum_ior, iorAbove);
        }

        const auto topR = calcReflectAmplitude(thetaAbove, theta, iorAbove, ior);
        const auto topT = calcRefractAmplitude(thetaAbove, theta, iorAbove, ior);
        // keep the temporary: assigning to `amplitudes` directly, GCC computes the new t from the new r (miscompile, GCC 13 to 16)
        const auto next = transmitStep(amplitudes, topR, topT, layerPhase(theta, ior, thickness, wavelength));
        amplitudes      = next;

        if (j > 0) thickness = coating.layers[j - 1].thickness;
        ior   = iorAbove;
        theta = thetaAbove;
    }

    ray.electric_field = interceptFoil(ray.electric_field, ray.direction, col.normal, amplitudes.t);
    ray.order          = 0;
}

// TODO: the semantics of an aperture are not decided yet. until then a ray passes it unchanged.
ALPAKA_FN_ACC void behaveAperture(Ray& __restrict, const model_core::ApertureBehavior& __restrict) {}

ALPAKA_FN_ACC void behaveDetector(Ray& __restrict ray) { ray.order = 0; }

ALPAKA_FN_ACC
void behave(Ray& __restrict ray, const CollisionPoint& __restrict col, const model_core::Behavior& __restrict behavior,
            const model_core::MaterialTable& __restrict materials) {
    static_assert(std::variant_size_v<model_core::Behavior> == 8, "behave handles every Behavior alternative");

    if (const auto* mirror = std::get_if<model_core::MirrorBehavior>(&behavior)) {
        behaveMirror(ray, *mirror, col, materials);
    } else if (const auto* grating = std::get_if<model_core::GratingBehavior>(&behavior)) {
        behaveGrating(ray, *grating, col);
    } else if (const auto* slit = std::get_if<model_core::SlitBehavior>(&behavior)) {
        behaveSlit(ray, *slit);
    } else if (const auto* rzp = std::get_if<model_core::RzpBehavior>(&behavior)) {
        behaveRZP(ray, *rzp, col);
    } else if (const auto* crystal = std::get_if<model_core::CrystalBehavior>(&behavior)) {
        behaveCrystal(ray, *crystal, col);
    } else if (std::holds_alternative<model_core::DetectorBehavior>(behavior)) {
        behaveDetector(ray);
    } else if (const auto* foil = std::get_if<model_core::FoilBehavior>(&behavior)) {
        behaveFoil(ray, *foil, col, materials);
    } else if (const auto* aperture = std::get_if<model_core::ApertureBehavior>(&behavior)) {
        behaveAperture(ray, *aperture);
    } else {
        RAYX_DETAIL_KERNEL_THROW("invalid behavior type!");
    }
}

}  // namespace rayx::detail::kernel
