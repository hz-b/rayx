/**
 *  @file
 *  @brief The model as a user of rayx writes it.
 *
 *  Conventions of the whole model:
 *  - Units: lengths in mm, angles in rad, photon energies in eV. Exception: thicknesses of coating layers and foils
 *    are in nm.
 *  - Coordinates are right-handed. The beam travels along +z, y is up, so x = cross(y, z) points to the left, looking
 *    downstream.
 *  - `globalTransform` maps an object's local frame to the global one. Moving every object of a beamline by the same
 *    rigid motion changes no result recorded in the objects' own frames.
 *  - A source emits along its local +z. A ray's direction is built from a horizontal angle phi and a vertical angle
 *    psi: (cos psi sin phi, -sin psi, cos psi cos phi).
 *  - An element's surface lies in its local xz plane with its normal along local +y. A ray arriving at grazing angle
 *    theta travels along local (0, -sin theta, cos theta); a mirror reflects it to (0, sin theta, cos theta).
 *  - Fields are complex amplitudes of e^{i(k.r - omega t)}: in free space a ray's phase grows by +k times its optical
 *    path. Refractive indices are n = 1 - delta + i beta, beta >= 0 absorbing.
 *
 *  Every type here is declared in this header, independently of the internal model (model_ir.h), so that this is the
 *  one place documenting what a user writes. model_api_to_ir.cpp converts it to the internal model, written so that the
 *  two cannot drift apart unnoticed: a field added to or removed from either side fails to compile there, or warns.
 */

#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <glm.hpp>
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

/**
 *  The areas bound an element's surface. They lie in the element's local xz plane, centred on its origin: a ray hitting
 *  the surface outside the area misses the element.
 */

/// no bound: the surface extends without end
struct UnlimitedArea {};

/// a rectangle, `width` [mm] along local x and `height` [mm] along local z
struct RectArea {
    double width;
    double height;
};

/// an ellipse, its diameters [mm] along local x (`horizontalDiameter`) and local z (`verticalDiameter`)
struct EllipseArea {
    double horizontalDiameter;
    double verticalDiameter;
};

/**
 *  a trapezoid, symmetric about local z, `height` [mm] along local z. `topWidth` [mm] is the width of its edge at
 *  z = -height / 2, `bottomWidth` [mm] that of its edge at z = +height / 2.
 */
struct TrapezoidArea {
    double topWidth;
    double bottomWidth;
    double height;
};

using Area = std::variant<UnlimitedArea, RectArea, EllipseArea, TrapezoidArea>;

/// the areas a slit's opening and beamstop can take
using DiffractiveArea = std::variant<RectArea, EllipseArea>;

/// a plane: the local xz plane
struct FlatCurvature {};

/**
 *  the quadric surface a11 x^2 + a22 y^2 + a33 z^2 + 2 a12 x y + 2 a13 x z + 2 a23 y z + 2 a14 x + 2 a24 y + 2 a34 z
 *  + a44 = 0, in the element's local frame. `icurv` selects which of the two intersections of a ray with the quadric
 *  counts as the hit.
 */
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

/// a toroid with radii [mm] `longRadius` (meridional, along local z) and `shortRadius` (sagittal, along local x)
struct ToroidCurvature {
    double longRadius;
    double shortRadius;
    ToroidType toroidType;
};

/// a cubic surface: the quadric coefficients a.., the cubic coefficients b.., rotated by `psi` [rad] about local x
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

// TODO: rework curvature api. the structs dont seem to be intuitive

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

/// random tilts of the surface normal, gaussian with these standard deviations [arcsec], sagittal and meridional
struct SlopeError {
    double saggitalRms;
    double meridionalRms;
};

struct CoatingLayer {
    Material material;
    double thickness;  ///< [nm], unlike other lengths
};

/**
 *  The layers on a mirror's or foil's substrate, from layer 0, facing vacuum, down to the one on the substrate. The
 *  stack reflects and transmits as the textbook recursion over sharp interfaces does (Parratt for reflection, Airy
 *  for transmission), for any number of layers, s and p alike; a layer of thickness 0 is no layer.
 */
using Coating = std::vector<CoatingLayer>;

/// records the rays hitting it, and lets them pass unchanged
struct DetectorBehavior {};

/// a slit diffracts the rays passing its opening
struct SlitBehavior {
    DiffractiveArea slitArea;                     ///< the opening; a ray outside it is absorbed
    std::optional<DiffractiveArea> beamstopArea;  ///< a stop inside the opening; a ray inside it is absorbed. nullopt for none
};

/**
 *  a reflection grating, diffracting into order `orderOfDiffraction`. Its line density varies along local z as
 *  lineDensity (1 + 2 vls[0] z + 3 vls[1] z^2 + ... + 7 vls[5] z^6).
 */
struct GratingBehavior {
    int orderOfDiffraction;
    double lineDensity;  ///< [lines/mm] at the element's origin
    std::array<double, 6> vls;
};

/// a reflection zone plate, given by its design parameters
struct RzpBehavior {
    int imageType;
    int rzpType;
    int derivationMethod;
    int designOrderOfDiffraction;
    int orderOfDiffraction;
    int additionalOrder;
    double designWavelength;
    double fresnelZOffset;
    double designSagittalEntranceArmLength;
    double designSagittalExitArmLength;
    double designMeridionalEntranceArmLength;
    double designMeridionalExitArmLength;
    double designAlphaAngle;
    double designBetaAngle;
};

/// a crystal, reflecting by Bragg diffraction
struct CrystalBehavior {
    double dSpacing2;       ///< twice the spacing of the diffracting lattice planes
    double unitCellVolume;  ///< [nm^3]
    double offsetAngle;     ///< [rad] the angle between the lattice planes and the surface
    double structureFactorReF0;
    double structureFactorImF0;
    double structureFactorReFH;
    double structureFactorImFH;
    double structureFactorReFHC;
    double structureFactorImFHC;
};

/**
 *  A foil transmits through the stack vacuum | coating | substrate | vacuum, the coating ordered from layer 0 down to
 *  the substrate. Transmission through a foil is reciprocal: a foil transmits the same from either face, so rayx walks
 *  the stack in this one order for a ray hitting either face.
 */
struct FoilBehavior {
    Material substrate;
    double substrateThickness;  ///< [nm], unlike other lengths
    Coating coating;
};

/**
 *  A mirror reflects off the stack vacuum | coating | substrate, the coating ordered from the top, facing vacuum, down
 *  to the substrate; the substrate is infinitely thick.
 */
struct MirrorBehavior {
    Material substrate;
    Coating coating;
};

using Behavior =
    std::variant<DetectorBehavior, SlitBehavior, FoilBehavior, MirrorBehavior, GratingBehavior, RzpBehavior, CrystalBehavior>;

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

struct SurfaceElement {
    glm::dmat4 globalTransform;
    Area area;
    Curvature curvature;
    SlopeError slopeError;
    Behavior behavior;
};

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

/**
 *  The distributions of a PointSource, each drawn independently per ray:
 *  - a double: that value, always.
 *  - UniformDistribution{center, width}: uniform on [center - width / 2, center + width / 2]; width is the full width.
 *  - GaussianDistribution{mean, standardDeviation}: normal.
 *  - WeightedValuesDistribution: see its own documentation.
 */
struct UniformDistribution {
    double center;
    double width;
};

struct GaussianDistribution {
    double mean;
    double standardDeviation;
};

/// draws from `values`, weighted by `weights`
struct WeightedValuesDistribution {
    struct Weighted {
        std::vector<double> weights;  ///< one weight per value of the distribution, so the same size
        /**
         *  false: only the values themselves are drawn, each with probability proportional to its weight.
         *  true: the weights are samples of a density at the values, which is linear in between, and any value from the
         *  first to the last can be drawn. The values must then be sorted ascending.
         */
        bool smooth;
    };

    std::vector<double> values;
    std::optional<Weighted> weights;  ///< nullopt: all values weigh the same
};

using Distribution = std::variant<double, UniformDistribution, GaussianDistribution, WeightedValuesDistribution>;

/**
 *  numSamples values evenly spaced from `from` to `to`, both included: the first value is exactly from, the last
 *  exactly to, and value i between them is from + i (to - from) / (numSamples - 1) up to round-off. With
 *  numSamples == 1 the only value is `from`. `to` may be below `from`, which runs the values backwards.
 *  numSamples must be at least 1.
 *
 *  couplingId: distributions of one ProductSource with the same couplingId step through their values together, with
 *  the same index, and must have the same number of values. nullopt: this distribution is a dimension of its own.
 */
struct LinSpaceDistribution {
    std::optional<int> couplingId;
    double from;
    double to;
    int numSamples;
};

/**
 *  the values in the order they are listed, one per sample; at least one.
 *
 *  couplingId: as for LinSpaceDistribution.
 */
struct ValuesDistribution {
    std::optional<int> couplingId;
    std::vector<double> values;
};

using ProductDistribution = std::variant<double, ValuesDistribution, LinSpaceDistribution>;

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

/**
 *  randomly sampled source.
 *  ray attributes are independently sampled from the specified distributions.
 *  can create coherent plane or spherical waves.
 *
 *  Emits exactly numRays rays. The draws depend only on the trace's seed and the ray's index, so the same seed gives
 *  the same rays.
 */
struct PointSource {
    glm::dmat4 globalTransform;

    int numRays;
    /**
     *  moves each ray's start along its own direction [mm], once origin and direction are drawn. A negative shift starts
     *  the rays before their origin, so that rays of different directions all pass through it, at the same optical path
     *  length: a sweep of incidence angles onto one spot of a mirror, or a beam converging onto a sample.
     */
    double originShiftAlongDirection;
    std::array<Distribution, 3> rayOrigin;
    std::array<Distribution, 2> rayAngle;
    Distribution rayEnergy;
    LocalElectricField polarization;

    RAYX_API bool isCoherent() const;
};

/**
 *  product sampled source: one ray per combination of its distributions' values, repeated numRaysPerCombination times.
 *  can create coherent plane or spherical waves.
 *
 *  Dimensions: a fixed value (a double) is none. Every other distribution is one dimension, except that distributions
 *  sharing a couplingId form a single dimension together, stepping through their values with the same index. The
 *  dimensions are ordered as the distributions are listed -- origin x, y, z, angle phi, psi, energy -- and a coupled
 *  group takes the place of its first member.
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
    glm::dmat4 globalTransform;

    int numRaysPerCombination;
    /**
     *  moves each ray's start along its own direction [mm], once origin and direction are drawn. A negative shift starts
     *  the rays before their origin, so that rays of different directions all pass through it, at the same optical path
     *  length: a sweep of incidence angles onto one spot of a mirror, or a beam converging onto a sample.
     */
    double originShiftAlongDirection;
    std::array<ProductDistribution, 3> rayOrigin;
    std::array<ProductDistribution, 2> rayAngle;
    ProductDistribution rayEnergy;
    LocalElectricField polarization;

    /// numRaysPerCombination times the number of values of every couple.
    /// throws InvalidInputError if coupled distributions differ in their number of values
    RAYX_API int numRays() const;

    RAYX_API bool isCoherent() const;
};

/// the formulas for the size and divergence of an undulator's photon beam
enum class UndulatorSigmaType { Standard, Accurate };

/// an undulator: a gaussian photon beam, folded with the electron beam's size and divergence
struct SimpleUndulatorSource {
    glm::dmat4 globalTransform;

    int numRays;
    UndulatorSigmaType undulatorSigmaType;
    double undulatorLength;
    double electronSigmaX;   ///< [um] the electron beam's size along x
    double electronSigmaXs;  ///< [urad] the electron beam's divergence along x
    double electronSigmaY;   ///< [um] the electron beam's size along y
    double electronSigmaYs;  ///< [urad] the electron beam's divergence along y
    double depth;
    double photonEnergy;
    LocalElectricField polarization;
};

/// the direction the electrons circulate in
enum class ElectronEnergyOrientation { Clockwise, Counterclockwise };

/// a bending magnet: synchrotron radiation from electrons on a circular arc
struct DipoleSource {
    glm::dmat4 globalTransform;

    int numRays;
    double bendingRadius;
    ElectronEnergyOrientation electronEnergyOrientation;
    double width;
    double height;
    double electronEnergy;
    double criticalEnergy;  ///< [keV]
    double photonEnergy;
    double verticalElectronBeamDivergence;
    double energySpread;
    double horizontalDivergence;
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

struct Beamline {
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
