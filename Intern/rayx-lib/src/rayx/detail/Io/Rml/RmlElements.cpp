#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Io/Rml/RayUiDensities.h"
#include "rayx/detail/Io/Rml/RmlTranslate.h"

namespace rayx::detail::rml {

namespace {

using namespace model_api;

/// h c, to turn a photon energy [eV] into a wavelength [nm]
constexpr double HC_EV_NM = 1239.841984332002622;

//////////////////////////////////////////////////////////////
// placement
//////////////////////////////////////////////////////////////

/// parameters whose only effect is the placement, which worldPosition and world*direction already hold
void ignorePlacementParameters(ObjectReader& r) {
    r.ignore({"distancePreceding", "azimuthalAngle", "grazingIncAngle", "normalIncidenceAngle", "distanceImagePlane", "deviationAngle", "alpha",
              "beta", "gratingMount", "designEnergyMounting", "cFactor", "halfConeAngle", "pimpaleX0", "pimpaleY0", "premirrorMountPsi0",
              "systemMount", "premirrorShiftZ", "pimpaleAlpha1", "pimpaleAlpha2", "pimpaleAlpha3", "distancePremirrorGrating",
              // the misalignment, which Ray-UI has already applied to the world coordinates
              "alignmentError", "misalignmentCoordinateSystem", "translationXerror", "translationYerror", "translationZerror", "rotationXerror",
              "rotationYerror", "rotationZerror"});
}

/**
 *  Ray-UI describes an image plane, a slit and a foil in their xy plane, with the beam arriving along +z. rayx's
 *  surfaces lie in the xz plane with the normal along +y, so the local frame becomes x = x, y = -z (the normal, facing
 *  the incoming beam), z = y (up).
 */
glm::dmat4 xyDesignPlaneToXz() {
    glm::dmat4 m(1.0);
    m[1] = glm::dvec4(0, 0, -1, 0);  // rayx's y in Ray-UI's frame
    m[2] = glm::dvec4(0, 1, 0, 0);   // rayx's z in Ray-UI's frame
    return m;
}

//////////////////////////////////////////////////////////////
// area
//////////////////////////////////////////////////////////////

constexpr int SHAPE_RECTANGLE = 0;
constexpr int SHAPE_ELLIPSE   = 1;
constexpr int SHAPE_TRAPEZOID = 2;

/// the area from geometricalShape, totalWidth along x, and `lengthId` along rayx's z
Area readArea(ObjectReader& r, const char* lengthId) {
    const int shape     = r.integer("geometricalShape");
    const double width  = r.number("totalWidth");
    const double length = r.number(lengthId);
    switch (shape) {
        case SHAPE_RECTANGLE:
            return RectArea{.width = width, .height = length};
        case SHAPE_ELLIPSE:
            return EllipseArea{.horizontalDiameter = width, .verticalDiameter = length};
        case SHAPE_TRAPEZOID:
            return TrapezoidArea{.topWidth = width, .bottomWidth = r.number("totalWidthB"), .height = length};
        default:
            r.fail("geometricalShape", "is " + std::to_string(shape) + ", expected 0 (rectangle), 1 (elliptical) or 2 (trapezoid)");
    }
}

//////////////////////////////////////////////////////////////
// slope error
//////////////////////////////////////////////////////////////

SlopeError readSlopeError(ObjectReader& r) {
    const std::initializer_list<std::string_view> ids = {"slopeError",
                                                         "profileKind",
                                                         "profileFile",
                                                         "slopeErrorSag",
                                                         "slopeErrorMer",
                                                         "thermalDistortionAmp",
                                                         "thermalDistortionSigmaX",
                                                         "thermalDistortionSigmaZ",
                                                         "cylindricalBowingAmp",
                                                         "cylindricalBowingRadius"};

    // 0 is "Yes", 1 is "No"
    if (!r.has("slopeError") || r.integer("slopeError") != 0) {
        r.ignore(ids);
        return SlopeError{.saggitalRms = 0.0, .meridionalRms = 0.0};
    }

    // rayx's kernel reads the slope error in arcsec, as Ray-UI writes it
    const auto error = SlopeError{.saggitalRms = r.number("slopeErrorSag"), .meridionalRms = r.number("slopeErrorMer")};

    if (r.has("profileKind") && r.integer("profileKind") != 2) r.skip("profileKind", "rayx models no surface profile, only the rms slope error");
    r.ignore({"profileKind", "profileFile"});
    for (const auto* id :
         {"thermalDistortionAmp", "thermalDistortionSigmaX", "thermalDistortionSigmaZ", "cylindricalBowingAmp", "cylindricalBowingRadius"})
        r.skipUnless(id, 0.0, "rayx models no thermal distortion or cylindrical bowing, only the rms slope error");
    r.ignore(ids);
    return error;
}

//////////////////////////////////////////////////////////////
// materials and coatings
//////////////////////////////////////////////////////////////

/// the material named by `formulaId`, at the density `densityId`; RAY-UI's density if the file has none
Material readMaterial(ObjectReader& r, const std::string& formulaId, const std::string& densityId) {
    const auto formula = r.text(formulaId);
    if (formula.empty()) r.fail(formulaId, "is empty, expected a chemical formula");

    double density = 0;
    if (r.has(densityId)) {
        density = r.number(densityId);
    } else if (const auto d = rayUiDensity(formula)) {
        density = *d;
        RAYX_VERB << "RAY-UI import: " << r.describe() << ": no parameter '" << densityId << "', taking RAY-UI's density " << density << " g/cm^3 of "
                  << formula;
    } else {
        r.fail(densityId, "is missing, and RAY-UI has no density of '" + formula + "'");
    }
    if (density <= 0) r.fail(densityId, "is not positive");
    return Material{.formula = formula, .density = density};
}

/// the substrate, named by materialSubstrate or, in older files, elementSubstrate
Material readSubstrate(ObjectReader& r) {
    const char* id = r.has("materialSubstrate") ? "materialSubstrate" : "elementSubstrate";
    if (!r.has(id)) r.fail("materialSubstrate", "is missing");
    return readMaterial(r, id, "densitySubstrate");
}

constexpr int COATING_NONE     = 0;
constexpr int COATING_ONE      = 1;
constexpr int COATING_MULTIPLE = 2;

constexpr const char* NO_ROUGHNESS = "rayx models no roughness";

/// reports a nonzero roughness of the substrate as skipped, and marks it as read
void skipSubstrateRoughness(ObjectReader& r) {
    r.skipUnless("roughnessSubstrate", 0.0, NO_ROUGHNESS);
    r.ignore("roughnessSubstrate");
}

/// layer `index` of RAY-UI's coating parameters: materialCoating<index>, thicknessCoating<index>, ...
CoatingLayer readNumberedLayer(ObjectReader& r, const std::string& suffix) {
    r.skipUnless("roughnessCoating" + suffix, 0.0, NO_ROUGHNESS);
    return CoatingLayer{
        .material  = readMaterial(r, "materialCoating" + suffix, "densityCoating" + suffix),
        .thickness = r.number("thicknessCoating" + suffix),  // nm
    };
}

/**
 *  The coating, ordered from the top layer, facing vacuum, down to the substrate, as rayx wants it.
 *
 *  - one coating: materialCoating1 (Ray-UI) or materialCoating (hand-written files)
 *  - multiple coatings, as Ray-UI writes them: numberLayer layers alternating between coating 1 (on top) and coating 2,
 *    under an optional top layer materialTopLayer
 *  - multiple coatings, as hand-written files write them: the <layer> children of the parameter Coating, the first on
 *    top, repeated cyclically up to NumberOfLayer layers
 */
Coating readCoating(ObjectReader& r) {
    const std::initializer_list<std::string_view> ids = {
        "surfaceCoating",    "coatingFile",       "numberLayer",       "NumberOfLayer",     "Coating",           "materialCoating",
        "thicknessCoating",  "roughnessCoating",  "densityCoating",    "materialTopLayer",  "thicknessTopLayer", "roughnessTopLayer",
        "densityTopLayer",   "materialCoating1",  "thicknessCoating1", "roughnessCoating1", "densityCoating1",   "materialCoating2",
        "thicknessCoating2", "roughnessCoating2", "densityCoating2"};

    const int type = r.has("surfaceCoating") ? r.integer("surfaceCoating") : COATING_NONE;

    // lateral thickness gradients of the coating
    for (const auto* id : {"lateralThicknessGradientCoating", "lateralThicknessGradientCoating1"})
        if (type != COATING_NONE) r.skipUnless(id, 0.0, "rayx models no lateral thickness gradient of a coating");
    r.ignore({"lateralThicknessGradientCoating", "lateralThicknessGradientCoating1", "gradientC1B1", "gradientC1B2", "gradientC1B3", "gradientC1B4",
              "gradientC1B5", "gradientC1B6", "gradientC1B7", "gradientC1B8"});

    if (type != COATING_NONE && r.has("coatingFile") && !r.text("coatingFile").empty())
        r.skip("coatingFile", "rayx reads no coating file, only the layers given in the beamline file");

    Coating coating;
    if (type == COATING_NONE) {
        // nothing
    } else if (type == COATING_ONE) {
        if (r.has("materialCoating")) {
            r.skipUnless("roughnessCoating", 0.0, NO_ROUGHNESS);
            coating.push_back(CoatingLayer{
                .material  = readMaterial(r, "materialCoating", "densityCoating"),
                .thickness = r.number("thicknessCoating"),
            });
        } else
            coating.push_back(readNumberedLayer(r, "1"));
    } else if (type == COATING_MULTIPLE || type == 3) {  // hand-written files use 3 for multiple coatings, too
        if (r.has("Coating")) {
            std::vector<CoatingLayer> defined;
            for (const auto* l = r.node("Coating")->first_node("layer"); l; l = l->next_sibling("layer")) {
                const auto attr = [&](const char* name) -> std::string {
                    const auto* a = l->first_attribute(name);
                    if (!a) r.fail("Coating", std::string("has a <layer> without the attribute ") + name);
                    return a->value();
                };
                const auto num = [&](const char* name) {
                    const auto s = attr(name);
                    char* end    = nullptr;
                    const auto v = std::strtod(s.c_str(), &end);
                    if (s.empty() || *end != 0) r.fail("Coating", std::string("has a <layer> whose ") + name + " is '" + s + "', not a number");
                    return v;
                };
                const auto formula = attr("material");
                const auto density = l->first_attribute("density") ? std::optional<double>(num("density")) : rayUiDensity(formula);
                if (!density) r.fail("Coating", "has a <layer> of '" + formula + "' without density, and RAY-UI has no density of it");
                if (!l->first_attribute("density"))
                    RAYX_VERB << "RAY-UI import: " << r.describe() << ": a <layer> of parameter 'Coating' has no density, taking RAY-UI's density "
                              << *density << " g/cm^3 of " << formula;
                if (l->first_attribute("roughness") && num("roughness") != 0.0)
                    RAYX_VERB << "RAY-UI import: " << r.describe() << ": skipped the roughness " << num("roughness")
                              << " nm of a <layer> of parameter 'Coating': " << NO_ROUGHNESS;
                defined.push_back(CoatingLayer{.material = {formula, *density}, .thickness = num("thickness")});
            }
            if (defined.empty()) r.fail("Coating", "has no <layer>");
            const int n = r.optInteger("NumberOfLayer").value_or(static_cast<int>(defined.size()));
            if (n <= 0) r.fail("NumberOfLayer", "is not positive");
            for (int i = 0; i < n; ++i) coating.push_back(defined[i % defined.size()]);
        } else {
            if (r.has("materialTopLayer") && !r.text("materialTopLayer").empty()) {
                r.skipUnless("roughnessTopLayer", 0.0, NO_ROUGHNESS);
                coating.push_back(CoatingLayer{
                    .material  = readMaterial(r, "materialTopLayer", "densityTopLayer"),
                    .thickness = r.number("thicknessTopLayer"),
                });
            }
            const int n = r.integer("numberLayer");
            if (n <= 0) r.fail("numberLayer", "is not positive");
            const auto first  = readNumberedLayer(r, "1");
            const auto second = n > 1 ? readNumberedLayer(r, "2") : first;
            for (int i = 0; i < n; ++i) coating.push_back(i % 2 == 0 ? first : second);
        }
    } else {
        r.fail("surfaceCoating", "is " + std::to_string(type) + ", expected 0 (substrate only), 1 (one coating) or 2 (multiple coatings)");
    }

    r.ignore(ids);
    return coating;
}

/// Ray-UI's "100%": a mirror or foil that loses nothing
void skipIdealReflectivity(ObjectReader& r, const char* id, const char* what) {
    r.skip(id, std::string("rayx has no lossless ") + what + "; using the Fresnel " + what + " of the substrate material instead");
}

constexpr int REFLECTIVITY_IDEAL    = 0;
constexpr int REFLECTIVITY_MATERIAL = 1;

MirrorBehavior readMirrorBehavior(ObjectReader& r) {
    // a hand-written file without any reflectivity parameters: Ray-UI's default mirror, "100%" on Au
    if (!r.has("reflectivityType") && !r.has("materialSubstrate") && !r.has("elementSubstrate")) {
        RAYX_VERB << "RAY-UI import: " << r.describe()
                  << ": skipped the reflectivity: the file has no reflectivityType, Ray-UI's default is '100%', and rayx has no lossless "
                     "reflectivity; using the Fresnel reflectivity of Ray-UI's default substrate Au at 19.3 g/cm^3 instead";
        const auto behavior = MirrorBehavior{.substrate = Material{.formula = "Au", .density = 19.3}, .coating = readCoating(r)};
        skipSubstrateRoughness(r);
        return behavior;
    }

    const int type = r.has("reflectivityType") ? r.integer("reflectivityType") : REFLECTIVITY_MATERIAL;
    if (type == REFLECTIVITY_IDEAL)
        skipIdealReflectivity(r, "reflectivityType", "reflectivity");
    else if (type != REFLECTIVITY_MATERIAL)
        r.skip("reflectivityType", "only '100%' and 'Derived by Material' are supported; using the Fresnel reflectivity of the substrate instead");
    else
        r.ignore("reflectivityType");

    // Ray-UI's display of the s and p reflectivity and phase it derives from the material at the design energy
    r.ignore({"reflectivitySenkrecht", "reflectivityParallel", "reflectivityPhase"});

    const auto behavior = MirrorBehavior{.substrate = readSubstrate(r), .coating = readCoating(r)};
    skipSubstrateRoughness(r);
    return behavior;
}

/// the material parameters of an element whose behavior has no material: gratings, zone plates
void skipMaterial(ObjectReader& r, const char* what) {
    const int type = r.has("reflectivityType") ? r.integer("reflectivityType") : REFLECTIVITY_IDEAL;
    if (type != REFLECTIVITY_IDEAL)
        r.skip("reflectivityType", std::string("rayx's ") + what + " has no material and reflects without loss; substrate and coating are ignored");
    else
        r.ignore("reflectivityType");

    // reflectivitySenkrecht, reflectivityParallel, reflectivityPhase: Ray-UI's display of the reflectivity it derives
    r.ignore({"reflectivitySenkrecht",
              "reflectivityParallel",
              "reflectivityPhase",
              "materialSubstrate",
              "elementSubstrate",
              "densitySubstrate",
              "roughnessSubstrate",
              "surfaceCoating",
              "coatingFile",
              "numberLayer",
              "NumberOfLayer",
              "Coating",
              "materialCoating",
              "thicknessCoating",
              "roughnessCoating",
              "densityCoating",
              "materialTopLayer",
              "thicknessTopLayer",
              "roughnessTopLayer",
              "densityTopLayer",
              "materialCoating1",
              "thicknessCoating1",
              "roughnessCoating1",
              "densityCoating1",
              "materialCoating2",
              "thicknessCoating2",
              "roughnessCoating2",
              "densityCoating2",
              "lateralThicknessGradientCoating",
              "lateralThicknessGradientCoating1",
              "gradientC1B1",
              "gradientC1B2",
              "gradientC1B3",
              "gradientC1B4",
              "gradientC1B5",
              "gradientC1B6",
              "gradientC1B7",
              "gradientC1B8"});
}

/// the efficiency model of a grating or zone plate, which rayx does not have: it diffracts every ray into the order
void skipEfficiency(ObjectReader& r) {
    constexpr int PROFILE_UNKNOWN = 3;
    const bool unknownProfile     = !r.has("lineProfile") || r.integer("lineProfile") == PROFILE_UNKNOWN;
    // with an unknown profile Ray-UI scales by the constant gratingEfficiency, which is no loss at 1
    if (unknownProfile) {
        r.skipUnless("gratingEfficiency", 1.0, "rayx diffracts without loss and models no grating efficiency");
    } else {
        r.skip("lineProfile", "rayx diffracts without loss and models no grating efficiency, nor a groove profile");
    }
    if (r.has("fullEfficiency") && r.integer("fullEfficiency") != 0) r.skip("fullEfficiency", "rayx models no grating efficiency");
    r.ignore({"lineProfile", "gratingEfficiency", "fullEfficiency", "blazeAngle", "aspectAngle", "grooveDepth", "grooveRatio",
              "multilayerFourierCoefficients", "multilayerIntegrationSteps"});
}

GratingBehavior readGratingBehavior(ObjectReader& r) {
    skipMaterial(r, "grating");
    skipEfficiency(r);

    std::array<double, 6> vls{};
    constexpr int SPACING_VLS = 1;
    if (r.integer("lineSpacing") == SPACING_VLS) {
        if (r.has("vlsDefinition") && r.integer("vlsDefinition") != 0)
            r.skip("vlsDefinition", "only the 'RAY Standard' definition of the line spacing is supported; the grating has constant line spacing");
        else
            for (int i = 0; i < 6; ++i) vls[i] = r.number("vlsParameter" + std::to_string(i + 1));
    }
    r.ignore({"vlsDefinition", "vlsParameter1", "vlsParameter2", "vlsParameter3", "vlsParameter4", "vlsParameter5", "vlsParameter6", "vlsParameterB2",
              "vlsParameterB3", "vlsParameterB4", "vlsParameterB5", "vlsParameterB6", "vlsParameterB7"});

    if (r.has("additionalOrder") && r.integer("additionalOrder") != 0)
        r.skip("additionalOrder", "rayx's grating diffracts into orderDiffraction only, it has no additional zeroth order");

    // the design energy of a spherical or toroidal grating sets its angles, which are part of the placement
    r.ignore({"designEnergy", "entranceArmLength", "exitArmLength", "entranceArmLengthSag", "exitArmLengthSag", "entranceArmLengthMer",
              "exitArmLengthMer"});

    return GratingBehavior{
        .orderOfDiffraction = r.integer("orderDiffraction"),
        .lineDensity        = r.number("lineDensity"),  // lines per mm
        .vls                = vls,
    };
}

//////////////////////////////////////////////////////////////
// curvatures
//////////////////////////////////////////////////////////////

/// RAY-UI's figure rotation 0 ("Yes"), 1 ("plane") or 2 ("a11")
FigureRotation readFigureRotation(ObjectReader& r) {
    const int v = r.integer("figureRotation");
    switch (v) {
        case 0:
            return FigureRotation::Yes;
        case 1:
            return FigureRotation::Plane;
        case 2:
            return FigureRotation::A11;
        default:
            r.fail("figureRotation", "is " + std::to_string(v) + ", expected 0 (yes), 1 (plane) or 2 (a11)");
    }
}

ToroidCurvature readToroid(ObjectReader& r) {
    // RAY-UI's toroids are concave
    return ToroidCurvature{.longRadius = r.number("longRadius"), .shortRadius = r.number("shortRadius"), .toroidType = ToroidType::Concave};
}

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

SurfaceElement surface(const glm::dmat4& transform, Area area, Curvature curvature, SlopeError slopeError, Behavior behavior) {
    return SurfaceElement{
        .globalTransform = transform,
        .area            = std::move(area),
        .curvature       = std::move(curvature),
        .slopeError      = slopeError,
        .behavior        = std::move(behavior),
    };
}

/// a mirror in Ray-UI's tangent frame, which is rayx's: area in xz, normal along +y
SurfaceElement mirror(ObjectReader& r, const glm::dmat4& transform, Curvature curvature) {
    ignorePlacementParameters(r);
    auto area       = readArea(r, "totalLength");
    auto slopeError = readSlopeError(r);
    return surface(transform, std::move(area), std::move(curvature), slopeError, readMirrorBehavior(r));
}

SurfaceElement translatePlaneMirror(ObjectReader& r, const glm::dmat4& t) { return mirror(r, t, FlatCurvature{}); }

SurfaceElement translateSphere(ObjectReader& r, const glm::dmat4& t) {
    // the radius follows from grazingIncAngle and the arm lengths, and Ray-UI writes it out
    r.ignore({"entranceArmLength", "exitArmLength"});
    return mirror(r, t, SphereCurvature{.radius = r.number("radius")});
}

SurfaceElement translateToroid(ObjectReader& r, const glm::dmat4& t) {
    r.ignore({"entranceArmLengthSag", "exitArmLengthSag", "entranceArmLengthMer", "exitArmLengthMer"});  // they set the radii
    return mirror(r, t, readToroid(r));
}

SurfaceElement translateCylinder(ObjectReader& r, const glm::dmat4& t) {
    const int direction = r.integer("bendingRadius");
    if (direction != 0 && direction != 1)
        r.fail("bendingRadius", "is " + std::to_string(direction) + ", expected 0 (long radius R) or 1 (short radius rho)");
    return mirror(r, t,
                  CylinderCurvature{
                      .direction         = direction == 0 ? CylinderDirection::LongRadiusR : CylinderDirection::ShortRadiusRho,
                      .radius            = r.number("radius"),
                      .incidenceAngle    = degToRad(r.number("grazingIncAngle")),
                      .entranceArmLength = r.number("entranceArmLength"),
                      .exitArmLength     = r.number("exitArmLength"),
                  });
}

SurfaceElement translateCone(ObjectReader& r, const glm::dmat4& t) {
    // Ray-UI writes the radii it derived from the angle and arms; rayx derives them again
    r.ignore({"upstreamRadius", "downstreamRadius"});
    return mirror(r, t,
                  ConeCurvature{
                      .incidenceAngle    = degToRad(r.number("grazingIncAngle")),
                      .entranceArmLength = r.number("entranceArmLength"),
                      .exitArmLength     = r.number("exitArmLength"),
                      .totalLength       = r.number("totalLength"),
                  });
}

SurfaceElement translateEllipsoid(ObjectReader& r, const glm::dmat4& t) {
    const auto figureRotation = readFigureRotation(r);
    const double a11          = r.number("parameter_a11");
    return mirror(r, t,
                  EllipsoidCurvature{
                      .entranceArmLength           = r.number("entranceArmLength"),
                      .exitArmLength               = r.number("exitArmLength"),
                      .shortHalfAxisB              = r.number("shortHalfAxisB"),
                      .longHalfAxisA               = r.number("longHalfAxisA"),
                      .designGrazingIncidenceAngle = degToRad(r.number("designGrazingIncAngle")),
                      .figureRotation              = figureRotation,
                      .parameterA11                = a11,
                  });
}

/**
 *  Ray-UI places a paraboloid by its axis frame: the origin on the mirror, z along the paraboloid's axis. rayx wants
 *  the tangent frame there, so the placement is turned about x by the angle the lowering turns the surface by, onto
 *  the normal at the origin, which is (0, y0, P) in the axis frame.
 */
SurfaceElement translateParaboloid(ObjectReader& r, const glm::dmat4& axisTransform) {
    const double armLength = r.number("armLength");
    const double p         = r.number("parameter_P");
    const double grazing   = degToRad(r.number("grazingIncAngle"));

    double a11 = 1;
    switch (readFigureRotation(r)) {
        case FigureRotation::Yes:
            a11 = 1;
            break;
        case FigureRotation::Plane:
            a11 = 0;
            break;
        case FigureRotation::A11:
            a11 = r.number("parameter_a11");
            break;
    }
    r.ignore("parameter_a11");

    const double y0     = armLength * std::sin(2 * grazing);
    const double length = std::hypot(y0, p);
    if (length == 0) r.fail("parameter_P", "and armLength give the paraboloid no normal at its origin");
    const double cosAlpha = y0 / length;
    const double sinAlpha = p / length;
    glm::dmat4 tangentInAxis(1.0);
    tangentInAxis[1] = glm::dvec4(0, cosAlpha, sinAlpha, 0);
    tangentInAxis[2] = glm::dvec4(0, -sinAlpha, cosAlpha, 0);

    // what Ray-UI's secondSurface switches is not documented; rayx intersects the quadric as any other, with icurv 1
    r.skipUnless("secondSurface", 0.0, "its meaning is unknown to rayx, which intersects the paraboloid as a quadric with icurv 1");

    return mirror(r, axisTransform * tangentInAxis,
                  ParaboloidCurvature{
                      .armLength       = armLength,
                      .parameterP      = p,
                      .parameterPType  = static_cast<double>(r.integer("parameter_P_type")),
                      .grazingIncAngle = grazing,
                      .parameterA11    = a11,
                  });
}

SurfaceElement translateExpertsOptics(ObjectReader& r, const glm::dmat4& t) {
    const double b[6] = {r.number("B12"), r.number("B13"), r.number("B21"), r.number("B23"), r.number("B31"), r.number("B32")};
    const bool cubic  = std::any_of(std::begin(b), std::end(b), [](double v) { return v != 0; });

    Curvature curvature;
    if (cubic) {
        r.ignore("surfaceBending");
        r.skip("tangentAngleBeta", "rayx's cubic surface takes one tangent angle, tangentAngleAlpha");
        curvature = CubicCurvature{
            .a11 = r.number("A11"),
            .a12 = r.number("A12"),
            .a13 = r.number("A13"),
            .a14 = r.number("A14"),
            .a22 = r.number("A22"),
            .a23 = r.number("A23"),
            .a24 = r.number("A24"),
            .a33 = r.number("A33"),
            .a34 = r.number("A34"),
            .a44 = r.number("A44"),
            .b12 = b[0],
            .b13 = b[1],
            .b21 = b[2],
            .b23 = b[3],
            .b31 = b[4],
            .b32 = b[5],
            .psi = degToRad(r.number("tangentAngleAlpha")),
        };
    } else {
        // a quadric has no tangent angles; they place the element, as grazingIncAngle does for the others
        r.ignore({"tangentAngleAlpha", "tangentAngleBeta"});
        curvature = QuadricCurvature{
            .icurv = r.integer("surfaceBending"),
            .a11   = r.number("A11"),
            .a12   = r.number("A12"),
            .a13   = r.number("A13"),
            .a14   = r.number("A14"),
            .a22   = r.number("A22"),
            .a23   = r.number("A23"),
            .a24   = r.number("A24"),
            .a33   = r.number("A33"),
            .a34   = r.number("A34"),
            .a44   = r.number("A44"),
        };
    }
    return mirror(r, t, std::move(curvature));
}

SurfaceElement grating(ObjectReader& r, const glm::dmat4& t, Curvature curvature) {
    ignorePlacementParameters(r);
    auto area       = readArea(r, "totalLength");
    auto slopeError = readSlopeError(r);
    return surface(t, std::move(area), std::move(curvature), slopeError, readGratingBehavior(r));
}

SurfaceElement translatePlaneGrating(ObjectReader& r, const glm::dmat4& t) { return grating(r, t, FlatCurvature{}); }

SurfaceElement translateSphericalGrating(ObjectReader& r, const glm::dmat4& t) {
    return grating(r, t, SphereCurvature{.radius = r.number("radius")});
}

SurfaceElement translateToroidalGrating(ObjectReader& r, const glm::dmat4& t) { return grating(r, t, readToroid(r)); }

SurfaceElement translateRzp(ObjectReader& r, const glm::dmat4& t) {
    ignorePlacementParameters(r);
    auto area       = readArea(r, "totalLength");
    auto slopeError = readSlopeError(r);
    skipMaterial(r, "reflection zone plate");
    skipEfficiency(r);

    Curvature curvature;
    const int curvatureType = r.integer("curvatureType");
    switch (curvatureType) {
        case 0:
            curvature = FlatCurvature{};
            break;
        case 1:
            curvature = readToroid(r);
            break;
        case 2:
            curvature = SphereCurvature{.radius = r.number("longRadius")};
            break;
        default:
            r.fail("curvatureType", "is " + std::to_string(curvatureType) + ", expected 0 (planar), 1 (toroidal) or 2 (spherical)");
    }
    r.ignore({"longRadius", "shortRadius"});

    constexpr int DESIGN_FRESNEL_OFFSET = 0;
    if (r.has("designType") && r.integer("designType") == DESIGN_FRESNEL_OFFSET)
        r.skip("designType", "rayx designs the zone plate by designBetaAngle, not by FresnelZOffset");
    r.ignore("designType");

    if (r.integer("derivationMethod") != 0) r.skip("derivationMethod", "rayx derives the zone plate by formulas only, not from coefficientsFile");
    r.ignore({"coefficientsFile"});

    if (r.has("refracMethod") && r.integer("refracMethod") != 1) r.skip("refracMethod", "rayx refracts by the 2D method only");
    r.ignore("refracMethod");

    for (const auto* id : {"elementOffsetZ", "elementOffsetZmanual", "meridionalIncidenceBeamDivergence"})
        r.skipUnless(id, 0.0, "rayx places the zone plate's pattern at the element's center");
    r.ignore(
        {"elementOffsetZType", "elementOffsetZ", "elementOffsetZmanual", "meridionalIncidenceBeamDivergence", "meridionalIncidenceFocusDistance"});

    // results Ray-UI computes from the design, for display
    r.ignore({"betaDiffraction", "zDcalc", "xDcalc", "Dz", "Dx", "stretchXdirection"});

    const double designEnergy = r.number("designEnergy");
    const auto behavior       = RzpBehavior{
              .imageType                         = r.integer("imageType"),
              .rzpType                           = r.integer("rzpType"),
              .derivationMethod                  = r.integer("derivationMethod"),
              .designOrderOfDiffraction          = r.integer("designOrderDiffraction"),
              .orderOfDiffraction                = r.integer("orderDiffraction"),
              .additionalOrder                   = r.integer("additionalOrder"),
              .designWavelength                  = designEnergy == 0 ? 0.0 : HC_EV_NM / designEnergy,  // nm
              .fresnelZOffset                    = r.number("FresnelZOffset"),
              .designSagittalEntranceArmLength   = r.number("entranceArmLengthSag"),
              .designSagittalExitArmLength       = r.number("exitArmLengthSag"),
              .designMeridionalEntranceArmLength = r.number("entranceArmLengthMer"),
              .designMeridionalExitArmLength     = r.number("exitArmLengthMer"),
              .designAlphaAngle                  = degToRad(r.number("designAlphaAngle")),
              .designBetaAngle                   = degToRad(r.number("designBetaAngle")),
    };
    return surface(t, std::move(area), std::move(curvature), slopeError, behavior);
}

SurfaceElement translateCrystal(ObjectReader& r, const glm::dmat4& t) {
    ignorePlacementParameters(r);
    auto area       = readArea(r, "totalLength");
    auto slopeError = readSlopeError(r);

    // what Ray-UI computed the structure factors and the d spacing from
    r.ignore({"crystalType", "crystalMaterial", "latticeStructure", "latticeConstant", "latticeConstantSecond", "firstMillerIndex",
              "secondMillerIndex", "thirdMillerIndex", "offsetAngleType"});
    if (r.has("dSpacingGradientSwitch") && r.integer("dSpacingGradientSwitch") != 0)
        r.skip("dSpacingGradientSwitch", "rayx models no gradient of the crystal's d spacing");
    r.ignore({"dSpacingGradientSwitch", "dSpacingGradient"});

    const auto behavior = CrystalBehavior{
        .dSpacing2            = r.number("dSpacing2"),       // 2d, nm
        .unitCellVolume       = r.number("unitCellVolume"),  // nm^3
        .offsetAngle          = degToRad(r.number("offsetAngle")),
        .structureFactorReF0  = r.number("structureFactorReF0"),
        .structureFactorImF0  = r.number("structureFactorImF0"),
        .structureFactorReFH  = r.number("structureFactorReFH"),
        .structureFactorImFH  = r.number("structureFactorImFH"),
        .structureFactorReFHC = r.number("structureFactorReFHC"),
        .structureFactorImFHC = r.number("structureFactorImFHC"),
    };
    return surface(t, std::move(area), FlatCurvature{}, slopeError, behavior);
}

SurfaceElement translateImagePlane(ObjectReader& r, const glm::dmat4& t) {
    ignorePlacementParameters(r);
    // an image plane is unlimited, unless the file gives it a shape
    Area area = UnlimitedArea{};
    if (r.has("geometricalShape")) area = readArea(r, "totalHeight");
    return surface(t * xyDesignPlaneToXz(), std::move(area), FlatCurvature{}, SlopeError{0.0, 0.0}, DetectorBehavior{});
}

std::optional<SurfaceElement> translateSlit(ObjectReader& r, const glm::dmat4& t, bool& skipped) {
    ignorePlacementParameters(r);
    auto area = readArea(r, "totalHeight");

    const auto diffractiveArea = [&](const char* shapeId, int shape, const char* widthId, const char* heightId) -> std::optional<DiffractiveArea> {
        const double width  = r.number(widthId);
        const double height = r.number(heightId);
        if (shape == SHAPE_RECTANGLE) return RectArea{.width = width, .height = height};
        if (shape == SHAPE_ELLIPSE) return EllipseArea{.horizontalDiameter = width, .verticalDiameter = height};
        skipped = true;
        RAYX_VERB << "RAY-UI import: skipped " << r.describe() << ": its " << shapeId << " " << shape
                  << " is no rectangle or ellipse, the only openings rayx's slit has";
        return std::nullopt;
    };

    const auto opening = diffractiveArea("openingShape", r.integer("openingShape"), "openingWidth", "openingHeight");
    if (!opening) return std::nullopt;

    // the central beamstop: 0 none, 1 rectangle, 2 ellipse
    std::optional<DiffractiveArea> beamstop;
    const int stop = r.integer("centralBeamstop");
    if (stop != 0) {
        beamstop = diffractiveArea("centralBeamstop", stop - 1, "stopWidth", "stopHeight");
        if (!beamstop) return std::nullopt;
    }
    r.ignore({"stopWidth", "stopHeight"});

    return surface(t * xyDesignPlaneToXz(), std::move(area), FlatCurvature{}, SlopeError{0.0, 0.0},
                   SlitBehavior{.slitArea = *opening, .beamstopArea = beamstop});
}

SurfaceElement translateFoil(ObjectReader& r, const glm::dmat4& t) {
    ignorePlacementParameters(r);
    auto area = readArea(r, "totalHeight");

    const int type = r.has("transmissionType") ? r.integer("transmissionType") : REFLECTIVITY_MATERIAL;
    if (type == REFLECTIVITY_IDEAL)
        skipIdealReflectivity(r, "transmissionType", "transmission");
    else if (type != REFLECTIVITY_MATERIAL)
        r.skip("transmissionType", "only '100%' and 'Derived by Material' are supported; using the transmission of the substrate instead");
    else
        r.ignore("transmissionType");

    const auto behavior = FoilBehavior{
        .substrate          = readSubstrate(r),
        .substrateThickness = r.number("thicknessSubstrate"),  // nm
        .coating            = readCoating(r),
    };
    skipSubstrateRoughness(r);
    return surface(t * xyDesignPlaneToXz(), std::move(area), FlatCurvature{}, readSlopeError(r), behavior);
}

}  // namespace

std::optional<model_api::Element> translateElement(ObjectReader& r, const glm::dmat4& parentTransform, bool& skipped) {
    skipped           = false;
    const auto& type  = r.type();
    const auto placed = [&]() { return parentTransform * readPlacement(r); };

    if (type == "ImagePlane") return translateImagePlane(r, placed());
    if (type == "Plane Mirror") return translatePlaneMirror(r, placed());
    if (type == "Sphere" || type == "Sphere Mirror") return translateSphere(r, placed());
    if (type == "Toroid") return translateToroid(r, placed());
    if (type == "Cylinder") return translateCylinder(r, placed());
    if (type == "Cone") return translateCone(r, placed());
    if (type == "Ellipsoid") return translateEllipsoid(r, placed());
    if (type == "Paraboloid") return translateParaboloid(r, placed());
    if (type == "Experts Optics") return translateExpertsOptics(r, placed());
    if (type == "Plane Grating") return translatePlaneGrating(r, placed());
    if (type == "Spherical Grating") return translateSphericalGrating(r, placed());
    if (type == "Toroidal Grating") return translateToroidalGrating(r, placed());
    if (type == "Reflection Zoneplate") return translateRzp(r, placed());
    if (type == "Crystal") return translateCrystal(r, placed());
    if (type == "Foil") return translateFoil(r, placed());
    if (type == "Slit") {
        auto slit = translateSlit(r, placed(), skipped);
        if (!slit) return std::nullopt;
        return *slit;
    }
    return std::nullopt;
}

}  // namespace rayx::detail::rml
