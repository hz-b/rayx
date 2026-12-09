/**
 *  @file
 *  @brief The model as a user of rayx writes it.
 *
 *  Conventions of the whole model:
 *  - Units: lengths in mm, angles in rad, photon energies in eV. Exceptions are marked where they occur: thicknesses of
 *    coating layers and foils and the crystal's lattice in nm, slope errors in arcsec, and the electron beams of the
 *    undulator and the dipole in the units of RAY-UI.
 *  - Coordinates are right-handed. The beam travels along +z, y is up, so x = cross(y, z) points to the left, looking
 *    downstream.
 *  - `globalTransform` maps an object's local frame to the global one. It must be a rigid motion: a rotation followed by
 *    a translation, with the last row (0, 0, 0, 1); a scale or shear distorts directions and normals. Moving every object
 *    of a beamline by the same rigid motion changes no result recorded in the objects' own frames.
 *  - A source emits along its local +z. A ray's direction is built from a horizontal angle phi and a vertical angle
 *    psi: (cos psi sin phi, -sin psi, cos psi cos phi).
 *  - An element's surface lies in its local xz plane with its normal along local +y. A ray arriving at grazing angle
 *    theta travels along local (0, -sin theta, cos theta); a mirror reflects it to (0, sin theta, cos theta).
 *  - Fields are complex amplitudes of e^{i(k.r - omega t)}: in free space a ray's phase grows by +k times its optical
 *    path. Refractive indices are n = 1 - delta + i beta, beta >= 0 absorbing.
 *  - Every number must be finite: no NaN, no infinity.
 *
 *  Field documentation reads: what it is [unit]; its valid range and rules. Every range and rule stated there, and every
 *  "must" elsewhere, is part of the input's contract. Input breaking one is invalid.
 *
 *  Keeping to the contract is the user's responsibility: rayx does not validate its input yet, and invalid input gives
 *  undefined results, possibly a crash or a silently wrong result. A validation layer that rejects invalid input with
 *  rayx::InvalidInputError (Io/Error.h) is planned; tests/validation/InvalidInput.cpp specifies it.
 *
 *  Every type here is declared in this header, independently of the internal model (model_ir.h), so that this is the
 *  one place documenting what a user writes. model_api_to_ir.cpp converts it to the internal model, written so that the
 *  two cannot drift apart unnoticed: a field added to or removed from either side fails to compile there, or warns.
 */

#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include "rayx/BuildConfig.h"
#include "rayx/ElectricField.h"
#include "rayx/Material/Material.h"
#include "rayx/Misc.h"

namespace rayx::model_api {

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

/// An area bounds an element's surface. It lies in the element's local xz plane, centred on its origin, and is tested
/// against the x and z of a ray's hit point: a ray hitting the surface outside the area misses the element.

/// no bound: the surface extends without end
struct UnlimitedArea {};

/// a rectangle
struct RectArea {
    double width;   ///< extent along local x [mm]; > 0
    double height;  ///< extent along local z [mm]; > 0
};

/// an ellipse
struct EllipseArea {
    double horizontalDiameter;  ///< diameter along local x [mm]; > 0
    double verticalDiameter;    ///< diameter along local z [mm]; > 0
};

/// a trapezoid, symmetric about local z
struct TrapezoidArea {
    double topWidth;     ///< width along local x of the edge at z = -`height` / 2 [mm]; > 0
    double bottomWidth;  ///< width along local x of the edge at z = +`height` / 2 [mm]; > 0
    double height;       ///< extent along local z [mm]; > 0
};

using Area = std::variant<UnlimitedArea, RectArea, EllipseArea, TrapezoidArea>;

/// the areas a slit's opening and beamstop can take
using DiffractiveArea = std::variant<RectArea, EllipseArea>;

// TODO: the curvatures will be reworked, and documented then. Their structs are not intuitive, and the lowering of
// Sphere, Ellipsoid, Paraboloid, Cone and Cylinder to a quadric is untested and in parts known to be wrong, so what
// their fields mean cannot be read off the code yet.

struct FlatCurvature {};

struct QuadricCurvature {
    int icurv;
    double a11;
    double a12;
    double a13;
    double a14;
    double a22;
    double a23;
    double a24;
    double a33;
    double a34;
    double a44;
};

enum class ToroidType {
    Convex,
    Concave,
};

struct ToroidCurvature {
    double longRadius;
    double shortRadius;
    ToroidType toroidType;
};

struct CubicCurvature {
    double a11;
    double a12;
    double a13;
    double a14;
    double a22;
    double a23;
    double a24;
    double a33;
    double a34;
    double a44;

    double b12;
    double b13;
    double b21;
    double b23;
    double b31;
    double b32;

    double psi;
};

struct SphereCurvature {
    double radius;
};

enum class FigureRotation { Yes, Plane, A11 };

struct EllipsoidCurvature {
    double entranceArmLength;
    double exitArmLength;
    double shortHalfAxisB;
    double longHalfAxisA;
    double designGrazingIncidenceAngle;
    FigureRotation figureRotation;
    double parameterA11;
};

struct ParaboloidCurvature {
    double armLength;
    double parameterP;
    double parameterPType;
    double grazingIncAngle;
    double parameterA11;
};

struct ConeCurvature {
    double incidenceAngle;
    double entranceArmLength;
    double exitArmLength;
    double totalLength;
};

enum class CylinderDirection {
    LongRadiusR,
    ShortRadiusRho,
};

struct CylinderCurvature {
    CylinderDirection direction;
    double radius;
    double incidenceAngle;
    double entranceArmLength;
    double exitArmLength;
};

using Curvature = std::variant<FlatCurvature, SphereCurvature, EllipsoidCurvature, ParaboloidCurvature, ConeCurvature, CylinderCurvature,
                               QuadricCurvature, ToroidCurvature, CubicCurvature>;

/// random tilts of the surface normal, drawn per hit
struct SlopeError {
    double saggitalRms;    ///< standard deviation of the normal's tilt about local z [arcsec]; >= 0, 0 for none
    double meridionalRms;  ///< standard deviation of the normal's tilt about local x [arcsec]; >= 0, 0 for none
};

/// a layer of a coating
struct CoatingLayer {
    /// the layer's material (rayx::Material): a formula of known elements, density > 0 [g/cm^3]. Its energy range limits
    /// the source's energies, see Beamline
    Material material;
    double thickness;  ///< [nm]; >= 0, 0 is no layer
};

/**
 *  The layers on a mirror's or foil's substrate, from layer 0, facing vacuum, down to the one on the substrate; empty
 *  for the bare substrate. The stack reflects and transmits as the textbook recursion over sharp interfaces does
 *  (Parratt for reflection, Airy for transmission), for any number of layers, s and p alike.
 */
using Coating = std::vector<CoatingLayer>;

/// records the rays hitting it, and lets them pass unchanged
struct DetectorBehavior {};

/**
 *  a slit: the element's area is its blade. A ray outside the area misses the slit; a ray inside the area but outside
 *  the opening, or inside the beamstop, is absorbed; the others pass, diffracted by the opening.
 */
struct SlitBehavior {
    /// the opening, in the local xz plane centred on the origin; should lie within the element's area. A RectArea
    /// diffracts by its `width` and `height`, an EllipseArea as a circle of its `verticalDiameter`
    DiffractiveArea slitArea;
    /// a stop within the opening, in the local xz plane centred on the origin; nullopt for none
    std::optional<DiffractiveArea> beamstopArea;
};

/// a reflection grating, diffracting every ray without loss. It has no material
struct GratingBehavior {
    int orderOfDiffraction;  ///< the order every ray is diffracted into; any integer, 0 reflects, the sign picks the side
    double lineDensity;      ///< line density at the local origin [lines/mm]; >= 0
    /// the line density's variation along local z [mm]: `lineDensity * (1 + 2 vls[0] z + 3 vls[1] z^2 + ... + 7 vls[5] z^6)`.
    /// `vls[k]` in [mm^-(k+1)]; all 0 for constant line spacing
    std::array<double, 6> vls;
};

/// a reflection zone plate, diffracting without loss, its local line density derived by formulas from its design: the
/// source and image points it images onto each other. It has no material
struct RzpBehavior {
    /// what it images, RAY-UI's codes: 0 point to point, 4 point to horizontal line, 5 point to horizontal divergent
    /// line, 12 astigmatic to astigmatic; no other value
    int imageType;
    int rzpType;                   ///< 0 elliptical, 1 meridional (lines vary along z only, as a VLS grating's); no other value
    int derivationMethod;          ///< 0, derived by formulas; no other value. Not used by the tracer
    int designOrderOfDiffraction;  ///< not used by the tracer, which derives the pattern for `orderOfDiffraction`
    int orderOfDiffraction;        ///< the order every ray is diffracted into; != 0
    int additionalOrder;           ///< 0 none, 1 each ray is reflected in order 0 instead with probability 1/2; no other value
    double designWavelength;       ///< [nm]; > 0
    double fresnelZOffset;         ///< [mm]. Not used by the tracer, which designs by `designBetaAngle`
    double designSagittalEntranceArmLength;    ///< sagittal distance from the source to the origin [mm]
    double designSagittalExitArmLength;        ///< sagittal distance from the origin to the image [mm]
    double designMeridionalEntranceArmLength;  ///< meridional distance from the source to the origin [mm]; used by `imageType` 12 only
    double designMeridionalExitArmLength;      ///< meridional distance from the origin to the image [mm]; used by `imageType` 12 only
    double designAlphaAngle;                   ///< grazing angle of incidence at the origin [rad]
    double designBetaAngle;                    ///< grazing angle of diffraction at the origin [rad]
};

/// a perfect crystal, reflecting by dynamical Bragg diffraction (Batterman and Cole, 1964) in the first order
struct CrystalBehavior {
    /// twice the spacing of the diffracting lattice planes [nm]; > 0. Only rays of wavelength <= `dSpacing2` have a Bragg angle
    double dSpacing2;
    double unitCellVolume;  ///< [nm^3]; > 0
    double offsetAngle;     ///< angle between the lattice planes and the surface [rad]; 0 for a symmetric reflection
    double structureFactorReF0;   ///< real part of the unit cell's structure factor F0 [electrons]
    double structureFactorImF0;   ///< imaginary part of F0 [electrons]
    double structureFactorReFH;   ///< real part of the structure factor FH of the reflection H [electrons]
    double structureFactorImFH;   ///< imaginary part of FH [electrons]
    double structureFactorReFHC;  ///< real part of the structure factor of -H [electrons]
    double structureFactorImFHC;  ///< imaginary part of the structure factor of -H [electrons]
};

/**
 *  A foil transmits through the stack vacuum | coating | substrate | vacuum. Transmission through a foil is reciprocal:
 *  a foil transmits the same from either face, so rayx walks the stack in this one order for a ray hitting either face.
 */
struct FoilBehavior {
    Material substrate;         ///< as `CoatingLayer::material`
    double substrateThickness;  ///< [nm]; >= 0
    Coating coating;            ///< the layers on the substrate's face towards local +y
};

/// A mirror reflects off the stack vacuum | coating | substrate
struct MirrorBehavior {
    Material substrate;  ///< infinitely thick; as `CoatingLayer::material`
    Coating coating;     ///< the layers on the substrate
};

using Behavior =
    std::variant<DetectorBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

struct SurfaceElement {
    /// maps the local frame to the global one; a rigid motion: rotation then translation, last row (0, 0, 0, 1)
    glm::dmat4 globalTransform;
    Area area;               ///< bounds the surface; a ray outside it misses the element
    Curvature curvature;     ///< the surface's shape
    SlopeError slopeError;   ///< tilts the normal at each hit, before the behavior acts
    Behavior behavior;       ///< what the element does to a ray hitting it
};

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

/**
 *  The distributions of a PointSource, each drawn independently per ray, in the unit of the field they are given for.
 *  A double is that value, always; as a `rayEnergy` it must lie within every material's energy range (see Beamline),
 *  and above 0.
 */

/// uniform on [center - width / 2, center + width / 2]
struct UniformDistribution {
    double center;  ///< [unit of the field]
    /// full width [unit of the field]; >= 0. As a `rayEnergy`: the whole interval must lie within every material's energy
    /// range (see Beamline), and above 0
    double width;
};

/// normal
struct GaussianDistribution {
    /// [unit of the field]. As a `rayEnergy`: must lie within every material's energy range (see Beamline)
    double mean;
    double standardDeviation;  ///< [unit of the field]; >= 0
};

/// draws from `values`, weighted by `weights`
struct WeightedValuesDistribution {
    /// the weights of the values, and how a value is drawn from them. Below, `values` is `WeightedValuesDistribution::values`
    struct Weighted {
        /// `weights[i]` is the weight of `values[i]`; must be the same size as `values`. Each >= 0, at least one > 0; need not
        /// sum to 1. Not sorted on their own: `weights[i]` stays at the index of its value
        std::vector<double> weights;
        /// false: only the values themselves are drawn, `values[i]` with probability `weights[i]` / (sum of the weights); the
        /// pairs may be in any order.
        /// true: `weights[i]` is the density at `values[i]`, linear between `values[i]` and `values[i + 1]`; any value
        /// from `values.front()` to `values.back()` can be drawn. `values` must be sorted ascending, `values[i] <= values[i + 1]`
        bool smooth;
    };

    /// [unit of the field]; at least one. As a `rayEnergy`: each must lie within every material's energy range (see
    /// Beamline), and above 0. Sorted ascending if `weights->smooth`, otherwise in any order
    std::vector<double> values;
    std::optional<Weighted> weights;  ///< nullopt: all values weigh the same
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, WeightedValuesDistribution>;

/// `numSamples` values evenly spaced from `from` to `to`, both included: value i is `from + i (to - from) / (numSamples - 1)`
/// up to round-off, the first exactly `from`, the last exactly `to`
struct LinSpaceDistribution {
    /// distributions of one ProductSource with the same `couplingId` step through their values together, with the same
    /// index, and must have the same number of values; nullopt: a dimension of its own
    std::optional<int> couplingId;
    double from;     ///< the first value [unit of the field]. As a `rayEnergy`: within every material's energy range (see Beamline), > 0
    double to;       ///< the last value [unit of the field]; may be below `from`. As a `rayEnergy`: as `from`
    int numSamples;  ///< the number of values; >= 1, 1 gives only `from`
};

/// the values in the order they are listed, one per sample
struct ValuesDistribution {
    std::optional<int> couplingId;  ///< as `LinSpaceDistribution::couplingId`
    /// [unit of the field]; at least one. As a `rayEnergy`: each within every material's energy range (see Beamline), > 0
    std::vector<double> values;
};

/// The distributions of a ProductSource, in the unit of the field they are given for. A double is that value, always;
/// as a `rayEnergy` it must lie within every material's energy range (see Beamline), and above 0
using ProductDistribution = std::variant<double, ValuesDistribution, LinSpaceDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

/**
 *  randomly sampled source: every ray's attributes are drawn independently from the distributions. Can create coherent
 *  plane or spherical waves. The draws depend only on the trace's seed and the ray's index, so the same seed gives the
 *  same rays.
 */
struct PointSource {
    /// maps the local frame to the global one, the source emitting along local +z; a rigid motion, as `SurfaceElement::globalTransform`
    glm::dmat4 globalTransform;

    int numRays;  ///< the number of rays emitted; >= 0
    /// moves each ray's start along its own direction, after origin and direction are drawn [mm]. Negative starts the rays
    /// before their origin, so that rays of all directions pass through it at the same optical path length
    double originShiftAlongDirection;
    std::array<Distribution, 3> rayOrigin;  ///< the start x, y, z in the local frame [mm]
    /// the direction's horizontal angle phi and vertical angle psi [rad]: direction (cos psi sin phi, -sin psi, cos psi cos phi)
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;  ///< the photon energy [eV]; > 0, within every material's energy range as the distribution states
    /// the field of every ray in its own frame: horizontal, vertical [arbitrary amplitude]; its squared norm is the
    /// ray's intensity
    LocalElectricField polarization;

    /// whether all rays belong to one wave: a point or a plane wave, i.e. fixed transverse origin or fixed angles,
    /// and fixed depth and energy
    RAYX_API bool isCoherent() const;
};

/**
 *  product sampled source: one ray per combination of its distributions' values, repeated `numRaysPerCombination` times.
 *  Can create coherent plane or spherical waves.
 *
 *  Dimensions: a fixed value (a double) is none. Every other distribution is one dimension, except that distributions
 *  sharing a `couplingId` form a single dimension together. The dimensions are ordered as the distributions are listed
 *  -- origin x, y, z, angle phi, psi, energy -- and a coupled group takes the place of its first member.
 *
 *  Order of the rays: a ray's index within the source is split over the dimensions in that order, the first varying
 *  fastest; what remains after the last dimension is the repetition, which varies slowest.
 *
 *  Example: RAY-UI's matrix source, x stepping with phi and y with psi, here also scanning the energy, which gives
 *  100 * 100 * 3 rays, x and phi varying fastest:
 *
 *      ProductSource{
 *          .numRaysPerCombination = 1,
 *          .rayOrigin    = {LinSpaceDistribution{.couplingId = 0, .from = -1.0, .to = 1.0, .numSamples = 100},
 *                           LinSpaceDistribution{.couplingId = 1, .from = -1.0, .to = 1.0, .numSamples = 100},
 *                           0.0},
 *          .rayAngle     = {LinSpaceDistribution{.couplingId = 0, .from = -0.01, .to = 0.01, .numSamples = 100},
 *                           LinSpaceDistribution{.couplingId = 1, .from = -0.005, .to = 0.005, .numSamples = 100}},
 *          .rayEnergy    = ValuesDistribution{.couplingId = std::nullopt, .values = {8000.0, 9000.0, 10000.0}},
 *          ...
 *      }
 */
struct ProductSource {
    glm::dmat4 globalTransform;  ///< as `PointSource::globalTransform`

    int numRaysPerCombination;                     ///< how often each combination is emitted; >= 0
    double originShiftAlongDirection;              ///< as `PointSource::originShiftAlongDirection` [mm]
    std::array<ProductDistribution, 3> rayOrigin;  ///< as `PointSource::rayOrigin` [mm]
    std::array<ProductDistribution, 2> rayAngle;   ///< as `PointSource::rayAngle` [rad]
    ProductDistribution rayEnergy;                 ///< as `PointSource::rayEnergy` [eV]
    LocalElectricField polarization;               ///< as `PointSource::polarization`

    /// `numRaysPerCombination` times the number of values of every couple.
    /// coupled distributions must have the same number of values (see `LinSpaceDistribution::couplingId`); this does
    /// not check it
    RAYX_API int numRays() const;

    /// as `PointSource::isCoherent`
    RAYX_API bool isCoherent() const;
};

/// the formulas for the size sigma and divergence sigma' of an undulator's own radiation, from the wavelength lambda and
/// the undulator's length L
enum class UndulatorSigmaType {
    Standard,  ///< sigma = sqrt(2 lambda L) / (2 pi), sigma' = sqrt(lambda / (2 L))
    Accurate,  ///< sigma = 3 / (4 pi) sqrt(lambda L), sigma' = 0.53 sqrt(lambda / L)
};

/// an undulator: a gaussian photon beam of a single energy, its size and divergence those of the undulator's own
/// radiation and of the electron beam added in quadrature
struct SimpleUndulatorSource {
    glm::dmat4 globalTransform;  ///< as `PointSource::globalTransform`

    int numRays;                            ///< the number of rays emitted; >= 0
    UndulatorSigmaType undulatorSigmaType;  ///< the formulas for the undulator's own radiation
    double undulatorLength;                 ///< [m]; > 0
    double electronSigmaX;                  ///< the electron beam's size along x, a standard deviation [um]; >= 0
    double electronSigmaXs;                 ///< the electron beam's divergence along x, a standard deviation [urad]; >= 0
    double electronSigmaY;                  ///< the electron beam's size along y, a standard deviation [um]; >= 0
    double electronSigmaYs;                 ///< the electron beam's divergence along y, a standard deviation [urad]; >= 0
    double depth;                           ///< full width of the uniform spread of the rays' start along z [mm]; >= 0
    /// the photon energy of every ray [eV]; > 0, within every material's energy range (see Beamline)
    double photonEnergy;
    LocalElectricField polarization;  ///< as `PointSource::polarization`
};

/// the direction the electrons circulate in. It sets the side (-x or +x) the arc bends to, and the handedness of the
/// circular polarization off the orbit plane
enum class ElectronEnergyOrientation { Clockwise, Counterclockwise };

/// a bending magnet: synchrotron radiation from electrons on a circular arc. The energies are drawn after the Schwinger
/// spectrum, the vertical angle and polarization after the radiation's angular distribution, folded with the electron
/// beam's vertical divergence
struct DipoleSource {
    glm::dmat4 globalTransform;  ///< as `PointSource::globalTransform`

    int numRays;                                          ///< the number of rays emitted; >= 0
    double bendingRadius;                                 ///< [m]; > 0
    ElectronEnergyOrientation electronEnergyOrientation;  ///< the direction the electrons circulate in
    double width;           ///< the electron beam's size along x, across the arc, a standard deviation, cut at 4.5 of them [mm]; >= 0
    double height;          ///< the electron beam's size along y, a standard deviation, cut at 4.5 of them [mm]; >= 0
    double electronEnergy;  ///< [GeV]; > 0
    /// the radiation's critical energy [keV]; must equal 3/2 hbar c gamma^3 / `bendingRadius`, gamma = `electronEnergy` /
    /// (m_e c^2). rayx does not derive it
    double criticalEnergy;
    double photonEnergy;  ///< the centre of the energy band [eV]; > 0
    double verticalElectronBeamDivergence;  ///< the electron beam's vertical divergence, a standard deviation [mrad]; >= 0
    /// full width of the uniform energy band around `photonEnergy` [eV]; >= 0. The whole band
    /// [`photonEnergy` - `energySpread` / 2, `photonEnergy` + `energySpread` / 2] must lie within every material's energy range
    /// (see Beamline), and above 0
    double energySpread;
    double horizontalDivergence;  ///< full width of the uniform fan of horizontal angles phi along the arc [rad]; >= 0
};

// TODO:
// struct FieldSource {
// };

// TODO: maybe we dont want to support this, yet
// struct InputSource {
//     glm::dmat4 globalTransform;
//
//     Rays rays;
//     std::optional<Distribution3> rayOrigin;
//     std::optional<Distribution3> rayAangle;
//     std::optional<Distribution> photonEnergy;
//     std::optional<LocalElectricField> polarization;
// };

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

using Element = std::variant<SurfaceElement>;
using Source  = std::variant<PointSource, ProductSource, SimpleUndulatorSource, DipoleSource>;
using Object  = rayx::detail::variant_cat_t<Element, Source>;

template <typename T>
constexpr bool isElement() {
    return rayx::detail::variant_contains_v<T, Element>;
}

template <typename T>
constexpr bool isSource() {
    return rayx::detail::variant_contains_v<T, Source>;
}

constexpr bool isElement(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isElement<std::decay_t<T>>(); }, object);
}

constexpr bool isSurfaceElement(const Element& element) { return std::holds_alternative<SurfaceElement>(element); }

constexpr bool isSurfaceElement(const Object& object) { return std::holds_alternative<SurfaceElement>(object); }

constexpr bool isSource(const Object& object) {
    return std::visit([]<typename T>(const T&) { return isSource<std::decay_t<T>>(); }, object);
}

/**
 *  A material's energy range: its refractive index is known only within the energy range of its table in Data/nff; a
 *  compound's range is the one all its elements share. "Within every material's energy range" means within the range
 *  shared by every material of the beamline: the substrate and every coating layer of every mirror and foil.
 */
struct Beamline {
    /// the sources and elements, in the order the rays visit them. Sequential tracing (Tracer.h), the only mode
    /// implemented: exactly one source, at index 0, and no other source; so not empty
    std::vector<Object> objects;
};

}  // namespace rayx::model_api

namespace rayx::detail {

/// the dimensions of a product source, see model_api::ProductSource
struct ProductDimensions {
    /// the dimension of each distribution, in the order origin x, y, z, angle phi, psi, energy. A fixed value has a
    /// dimension of size 1, which changes neither the order nor the number of rays
    std::array<int, 6> dimensionOf;
    /// the number of values of each dimension, in their order
    std::vector<int> sizes;
};

/// the dimensions of `source`'s distributions, see model_api::ProductSource. Does not validate: coupled distributions are
/// assumed to have the same number of values
ProductDimensions productDimensions(const model_api::ProductSource& source);

}  // namespace rayx::detail
