#include "rayx/detail/Model/model_api_to_ir.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Material/Nff.h"

namespace rayx::detail {

namespace {

class Context {
  public:
    Context()               = default;
    Context(const Context&) = delete;
    Context(Context&&)      = default;

    Context& operator=(const Context&) = delete;
    Context& operator=(Context&&)      = default;

    std::vector<Material> releaseMaterials() { return std::move(m_materials); }

    /**
     *  the index `material` gets in the baked material set. deduped on formula *and* density,
     *  because the same formula at two densities is two different refractive index tables.
     */
    int registerMaterial(const Material& material) {
        const auto same = [&](const Material& other) { return other.formula == material.formula && other.density == material.density; };

        auto it = std::find_if(m_materials.begin(), m_materials.end(), same);
        if (it != m_materials.end())
            return static_cast<int>(std::distance(m_materials.begin(), it));
        else {
            m_materials.push_back(material);
            return static_cast<int>(m_materials.size() - 1);
        }
    }

  private:
    std::vector<Material> m_materials;
};

// deleted function, that catches missing implementations of toIr() and prevents infinite recursion
// when compiller tries to call this function, it is probably because an implementation of toIr() is missing for a type
template <typename T>
void toIr(Context&, const T&) = delete;

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

// TODO: rework curvature lowering. all of these functions may be wrong and need testing

model_ir::Curvature toIr(Context&, const model_api::SphereCurvature& curv) {
    auto radius = curv.radius;

    return model_ir::QuadricCurvature{
        .icurv = 1,
        .a11   = 1,
        .a12   = 0,
        .a13   = 0,
        .a14   = 0,
        .a22   = 1,
        .a23   = 0,
        .a24   = -radius,
        .a33   = 1,
        .a34   = 0,
        .a44   = 0,
    };
}

model_ir::Curvature toIr(Context&, const model_api::EllipsoidCurvature& curv) {
    auto entranceArmLength  = curv.entranceArmLength;
    auto exitArmLength      = curv.exitArmLength;
    auto shortHalfAxisB     = curv.shortHalfAxisB;
    auto longHalfAxisA      = curv.longHalfAxisA;
    auto designGrazingAngle = curv.designGrazingIncidenceAngle;
    auto figureRotation     = curv.figureRotation;
    auto a11                = curv.parameterA11;

    // if design angle not given, take incidenceAngle
    // calc y0
    double y0 = 0.0;
    if (longHalfAxisA > shortHalfAxisB) {
        if (designGrazingAngle > 0) {
            y0 =
                -std::pow(shortHalfAxisB, 2) * 1 / std::tan(designGrazingAngle) / std::sqrt(std::pow(longHalfAxisA, 2) - std::pow(shortHalfAxisB, 2));
        } else {
            y0 = -shortHalfAxisB;
        }
    } else {
        y0 = 0.0;
    }

    // calc z0
    double z0 = 0.0;
    if (entranceArmLength > exitArmLength && -shortHalfAxisB < y0) {
        z0 = longHalfAxisA * std::sqrt(std::pow(shortHalfAxisB, 2) - std::pow(y0, 2)) / shortHalfAxisB;
    } else if (entranceArmLength < exitArmLength && -shortHalfAxisB < y0) {
        z0 = -longHalfAxisA * std::sqrt(std::pow(shortHalfAxisB, 2) - std::pow(y0, 2)) / shortHalfAxisB;
    } else {
        z0 = 0.0;
    }

    // calc mt
    double mt = 0;  // tangent slope
    if (longHalfAxisA > 0.0 && y0 < 0.0) { mt = std::pow(shortHalfAxisB / longHalfAxisA, 2) * z0 / y0; }

    // calculate a11
    if (figureRotation == model_api::FigureRotation::Yes) {
        a11 = 1;
    } else if (figureRotation == model_api::FigureRotation::Plane) {
        a11 = 0;
    }

    // a33, 34, 44
    // a11 from rml file

    const double tangentAngle = std::atan(mt);
    auto a22                  = std::pow(std::cos(tangentAngle), 2) + std::pow(shortHalfAxisB * std::sin(tangentAngle) / longHalfAxisA, 2);
    auto a23 =
        (std::pow(shortHalfAxisB, 2) - std::pow(longHalfAxisA, 2)) * std::cos(tangentAngle) * std::sin(tangentAngle) / std::pow(longHalfAxisA, 2);

    auto a24 = std::pow(shortHalfAxisB / longHalfAxisA, 2) * z0 * std::sin(tangentAngle) + y0 * std::cos(tangentAngle);
    auto a33 = std::pow(std::sin(tangentAngle), 2) + std::pow(shortHalfAxisB * std::cos(tangentAngle) / longHalfAxisA, 2);
    auto a34 = std::pow(shortHalfAxisB / longHalfAxisA, 2) * z0 * std::cos(tangentAngle) - y0 * std::sin(tangentAngle);
    auto a44 = -std::pow(shortHalfAxisB, 2) + std::pow(y0, 2) + std::pow(z0 * shortHalfAxisB / longHalfAxisA, 2);

    return model_ir::QuadricCurvature{
        .icurv = 1,
        .a11   = a11,
        .a12   = 0,
        .a13   = 0,
        .a14   = 0,
        .a22   = a22,
        .a23   = a23,
        .a24   = a24,
        .a33   = a33,
        .a34   = a34,
        .a44   = a44,
    };
}

model_ir::Curvature toIr(Context&, const model_api::ParaboloidCurvature& curv) {
    auto ArmLength       = curv.armLength;
    auto parameterP      = curv.parameterP;
    auto parameterPType  = curv.parameterPType;
    auto grazingIncAngle = curv.grazingIncAngle;
    auto a11             = curv.parameterA11;

    double a24, a34, a44, y0, z0;
    //---------- Calculation will be outsourced ----------------
    int sign = parameterPType == 0 ? 1 : -1;  // 0:collimate, 1:focussing

    double sin1 = std::sin(2 * grazingIncAngle);
    double cos1 = std::cos(2 * grazingIncAngle);  // Schaefers RAY-Book may have a different calculation

    y0 = ArmLength * sin1;
    z0 = ArmLength * cos1 * sign;

    a24 = -y0;
    a34 = -parameterP;
    a44 = std::pow(y0, 2) - 2 * parameterP * z0 - std::pow(parameterP, 2);

    // So far the quadric is in the paraboloid's axis frame: x^2 + (y - y0)^2 = 2 P (z + z0) + P^2, through the origin,
    // where its normal points along (0, y0, P), towards the focus. Every other surface is given in the mirror's
    // tangent frame, with the normal at the origin along +y, so rotate about x by the angle that turns (0, y0, P) onto
    // +y. In that frame the chief ray arrives along (0, -sin theta, cos theta), like on any other mirror.
    const double normalLength = std::hypot(y0, parameterP);
    const double cosAlpha     = y0 / normalLength;
    const double sinAlpha     = parameterP / normalLength;

    // the quadric as the symmetric matrix of X^T M X = 0 with X = (x, y, z, 1), and the rotation as X_axis = T X_tangent
    const glm::dmat4 m(a11, 0, 0, 0,    //
                       0, 1.0, 0, a24,  //
                       0, 0, 0, a34,    //
                       0, a24, a34, a44);
    const glm::dmat4 t(1, 0, 0, 0,                 //
                       0, cosAlpha, sinAlpha, 0,   // the tangent frame's y, the normal, in axis coordinates
                       0, -sinAlpha, cosAlpha, 0,  // its z
                       0, 0, 0, 1);
    const glm::dmat4 r = glm::transpose(t) * m * t;

    //---------------------------- Serialization -------------------------------
    return model_ir::QuadricCurvature{
        .icurv = 1,
        .a11   = r[0][0],
        .a12   = r[1][0],
        .a13   = r[2][0],
        .a14   = r[3][0],
        .a22   = r[1][1],
        .a23   = r[2][1],
        .a24   = r[3][1],
        .a33   = r[2][2],
        .a34   = r[3][2],
        .a44   = r[3][3],
    };
}

model_ir::Curvature toIr(Context&, const model_api::ConeCurvature& curv) {
    double incidence         = curv.incidenceAngle;
    double entranceArmLength = curv.entranceArmLength;
    double exitArmLength     = curv.exitArmLength;
    double zl                = curv.totalLength;

    double ra = entranceArmLength;
    double rb = exitArmLength;

    double zl2    = std::pow(zl / 2, 2);
    double sth    = std::sin(incidence);
    double cth    = std::cos(incidence);
    double rmax1  = std::sqrt(zl2 + std::pow(ra, 2) - zl * ra * cth);
    double rmax2  = std::sqrt(zl2 + std::pow(rb, 2) + zl * rb * cth);
    double rmin1  = std::sqrt(zl2 + std::pow(ra, 2) + zl * ra * cth);
    double rmin2  = std::sqrt(zl2 + std::pow(rb, 2) - zl * rb * cth);
    double thmax  = std::asin(ra * sth / rmax1);
    double thmin  = std::asin(ra * sth / rmin1);
    double sthmax = std::sin(thmax);
    double sthmin = std::sin(thmin);

    double upstreamRadius_R     = 2 * sthmax / (1 / rmax1 + 1 / rmax2);
    double downstreamRadius_rho = 2 * sthmin / (1 / rmin1 + 1 / rmin2);

    auto cm = std::pow((upstreamRadius_R - downstreamRadius_rho) / zl, 2);

    int icurv  = 0;
    double a11 = 1 - cm;
    double a22 = 1 - 2 * cm;
    double a23 = std::sqrt(cm - cm * cm);
    double a24 = 0;  //  TODO correct default?

    if (a22 > 0) icurv = 1;
    if (a23 != 0) {
        a24 = -a23 * (upstreamRadius_R / std::sqrt(cm) - zl / 2);
    } else if (a23 == 0) {
        a24 = -upstreamRadius_R;
    }

    return model_ir::QuadricCurvature{
        .icurv = icurv,
        .a11   = a11,
        .a12   = 0,
        .a13   = 0,
        .a14   = 0,
        .a22   = a22,
        .a23   = a23,
        .a24   = a24,
        .a33   = 0,
        .a34   = 0,
        .a44   = 0,
    };
}

model_ir::Curvature toIr(Context&, const model_api::CylinderCurvature& curv) {
    auto cyl_direction     = curv.direction;
    auto radius            = curv.radius;
    auto incidence         = curv.incidenceAngle;
    auto entranceArmLength = curv.entranceArmLength;
    auto exitArmLength     = curv.exitArmLength;

    double a11 = 0, a33 = 0, a24 = 0;
    if (cyl_direction == model_api::CylinderDirection::LongRadiusR) {  // X-DIR
        a11 = 0;
        a33 = 1;
        a24 = -radius;
    } else {  // Z_DIR/ SHORT_RADIUS_RHO
        a11 = 1;
        a33 = 0;
        a24 = -radius;
    }
    int icurv = 1;
    if (a24 > 0) icurv = -1;  // Translated from RAY.FOR

    // TODO: this is definitely wrong
    if (radius == 0) {
        if (cyl_direction == model_api::CylinderDirection::LongRadiusR) {
            radius = 2.0 / std::sin(incidence) / (1.0 / entranceArmLength + 1.0 / exitArmLength);
        } else {
            if (entranceArmLength == 0.0 || exitArmLength == 0.0 || incidence == 0.0) {
                radius = 0.0;
            } else {
                radius = 2.0 * std::sin(incidence) / (1.0 / entranceArmLength + 1.0 / exitArmLength);
            }
        }
    }

    return model_ir::QuadricCurvature{
        .icurv = icurv,
        .a11   = a11,
        .a12   = 0,
        .a13   = 0,
        .a14   = 0,
        .a22   = 1,
        .a23   = 0,
        .a24   = a24,
        .a33   = a33,
        .a34   = 0,
        .a44   = 0,
    };
}

//////////////////////////////////////////////////////////////
// one to one conversions
//
// model_api and model_ir are declared independently, and every type is converted here explicitly, so that the two
// cannot drift apart unnoticed:
// - the api value is taken apart with a structured binding: a field added to or removed from an api struct does not
//   compile until it is converted
// - the ir value is built with designated initializers: a field of an ir struct removed or renamed does not compile,
//   one added and not set warns (-Wmissing-field-initializers, -Wmissing-designated-field-initializers)
// - an empty struct cannot be taken apart, so both sides are asserted empty
// - an enum is converted by a switch without default: an enumerator added to the api enum warns (-Wswitch)
// - a variant is converted alternative by alternative through toIr: an api alternative without a conversion hits the
//   deleted toIr above. The sizes of both variants are asserted, so that an alternative added to either side is
//   looked at here
//////////////////////////////////////////////////////////////

double toIr(Context&, const double value) { return value; }

model_ir::UnlimitedArea toIr(Context&, const model_api::UnlimitedArea&) {
    static_assert(std::is_empty_v<model_api::UnlimitedArea> && std::is_empty_v<model_ir::UnlimitedArea>);
    return {};
}

model_ir::RectArea toIr(Context&, const model_api::RectArea& area) {
    const auto& [width, height] = area;
    return model_ir::RectArea{.width = width, .height = height};
}

model_ir::EllipseArea toIr(Context&, const model_api::EllipseArea& area) {
    const auto& [horizontalDiameter, verticalDiameter] = area;
    return model_ir::EllipseArea{.horizontalDiameter = horizontalDiameter, .verticalDiameter = verticalDiameter};
}

model_ir::TrapezoidArea toIr(Context&, const model_api::TrapezoidArea& area) {
    const auto& [topWidth, bottomWidth, height] = area;
    return model_ir::TrapezoidArea{.topWidth = topWidth, .bottomWidth = bottomWidth, .height = height};
}

model_ir::Area toIr(Context& ctx, const model_api::Area& area) {
    static_assert(std::variant_size_v<model_api::Area> == 4 && std::variant_size_v<model_ir::Area> == 4);
    return std::visit([&](const auto& a) -> model_ir::Area { return toIr(ctx, a); }, area);
}

model_ir::DiffractiveArea toIr(Context& ctx, const model_api::DiffractiveArea& area) {
    static_assert(std::variant_size_v<model_api::DiffractiveArea> == 2 && std::variant_size_v<model_ir::DiffractiveArea> == 2);
    return std::visit([&](const auto& a) -> model_ir::DiffractiveArea { return toIr(ctx, a); }, area);
}

model_ir::FlatCurvature toIr(Context&, const model_api::FlatCurvature&) {
    static_assert(std::is_empty_v<model_api::FlatCurvature> && std::is_empty_v<model_ir::FlatCurvature>);
    return {};
}

model_ir::QuadricCurvature toIr(Context&, const model_api::QuadricCurvature& curv) {
    const auto& [icurv, a11, a12, a13, a14, a22, a23, a24, a33, a34, a44] = curv;
    return model_ir::QuadricCurvature{
        .icurv = icurv,
        .a11   = a11,
        .a12   = a12,
        .a13   = a13,
        .a14   = a14,
        .a22   = a22,
        .a23   = a23,
        .a24   = a24,
        .a33   = a33,
        .a34   = a34,
        .a44   = a44,
    };
}

model_ir::ToroidType toIr(const model_api::ToroidType type) {
    switch (type) {
        case model_api::ToroidType::Convex:
            return model_ir::ToroidType::Convex;
        case model_api::ToroidType::Concave:
            return model_ir::ToroidType::Concave;
    }
    throw InvalidInputError() << "invalid ToroidType " << static_cast<int>(type);
}

model_ir::ToroidCurvature toIr(Context&, const model_api::ToroidCurvature& curv) {
    const auto& [longRadius, shortRadius, toroidType] = curv;
    return model_ir::ToroidCurvature{.longRadius = longRadius, .shortRadius = shortRadius, .toroidType = toIr(toroidType)};
}

model_ir::CubicCurvature toIr(Context&, const model_api::CubicCurvature& curv) {
    const auto& [a11, a12, a13, a14, a22, a23, a24, a33, a34, a44, b12, b13, b21, b23, b31, b32, psi] = curv;
    return model_ir::CubicCurvature{
        .a11 = a11,
        .a12 = a12,
        .a13 = a13,
        .a14 = a14,
        .a22 = a22,
        .a23 = a23,
        .a24 = a24,
        .a33 = a33,
        .a34 = a34,
        .a44 = a44,
        .b12 = b12,
        .b13 = b13,
        .b21 = b21,
        .b23 = b23,
        .b31 = b31,
        .b32 = b32,
        .psi = psi,
    };
}

model_ir::Curvature toIr(Context& ctx, const model_api::Curvature& curv) {
    // the api has more curvatures than the ir: the rest are lowered to quadrics above
    static_assert(std::variant_size_v<model_api::Curvature> == 9 && std::variant_size_v<model_ir::Curvature> == 4);
    return std::visit([&](const auto& c) -> model_ir::Curvature { return toIr(ctx, c); }, curv);
}

model_ir::SlopeError toIr(Context&, const model_api::SlopeError& error) {
    const auto& [saggitalRms, meridionalRms] = error;
    return model_ir::SlopeError{.saggitalRms = saggitalRms, .meridionalRms = meridionalRms};
}

//////////////////////////////////////////////////////////////
// behaviors
//////////////////////////////////////////////////////////////

model_ir::CoatingLayer toIr(Context& ctx, const model_api::CoatingLayer& layer) {
    const auto& [material, thickness] = layer;
    return model_ir::CoatingLayer{
        .thickness = thickness,
        .material  = ctx.registerMaterial(material),
    };
}

model_ir::Coating toIr(Context& ctx, const model_api::Coating& coating) {
    model_ir::Coating result;
    result.reserve(coating.size());
    for (const auto& layer : coating) result.push_back(toIr(ctx, layer));
    return result;
}

model_ir::DetectorBehavior toIr(Context&, const model_api::DetectorBehavior&) {
    static_assert(std::is_empty_v<model_api::DetectorBehavior> && std::is_empty_v<model_ir::DetectorBehavior>);
    return {};
}

model_ir::SlitBehavior toIr(Context& ctx, const model_api::SlitBehavior& behavior) {
    const auto& [slitArea, beamstopArea] = behavior;
    return model_ir::SlitBehavior{
        .slitArea     = toIr(ctx, slitArea),
        .beamstopArea = beamstopArea ? std::optional(toIr(ctx, *beamstopArea)) : std::nullopt,
    };
}

model_ir::FoilBehavior toIr(Context& ctx, const model_api::FoilBehavior& behavior) {
    const auto& [substrate, substrateThickness, coating] = behavior;
    return model_ir::FoilBehavior{
        .substrate          = ctx.registerMaterial(substrate),
        .substrateThickness = substrateThickness,
        .coating            = toIr(ctx, coating),
    };
}

model_ir::MirrorBehavior toIr(Context& ctx, const model_api::MirrorBehavior& behavior) {
    const auto& [substrate, coating] = behavior;
    return model_ir::MirrorBehavior{
        .substrate = ctx.registerMaterial(substrate),
        .coating   = toIr(ctx, coating),
    };
}

model_ir::GratingBehavior toIr(Context&, const model_api::GratingBehavior& behavior) {
    const auto& [orderOfDiffraction, lineDensity, vls] = behavior;
    return model_ir::GratingBehavior{.orderOfDiffraction = orderOfDiffraction, .lineDensity = lineDensity, .vls = vls};
}

model_ir::RzpBehavior toIr(Context&, const model_api::RzpBehavior& behavior) {
    const auto& [imageType, rzpType, derivationMethod, designOrderOfDiffraction, orderOfDiffraction, additionalOrder, designWavelength,
                 fresnelZOffset, designSagittalEntranceArmLength, designSagittalExitArmLength, designMeridionalEntranceArmLength,
                 designMeridionalExitArmLength, designAlphaAngle, designBetaAngle] = behavior;
    return model_ir::RzpBehavior{
        .imageType                         = imageType,
        .rzpType                           = rzpType,
        .derivationMethod                  = derivationMethod,
        .designOrderOfDiffraction          = designOrderOfDiffraction,
        .orderOfDiffraction                = orderOfDiffraction,
        .additionalOrder                   = additionalOrder,
        .designWavelength                  = designWavelength,
        .fresnelZOffset                    = fresnelZOffset,
        .designSagittalEntranceArmLength   = designSagittalEntranceArmLength,
        .designSagittalExitArmLength       = designSagittalExitArmLength,
        .designMeridionalEntranceArmLength = designMeridionalEntranceArmLength,
        .designMeridionalExitArmLength     = designMeridionalExitArmLength,
        .designAlphaAngle                  = designAlphaAngle,
        .designBetaAngle                   = designBetaAngle,
    };
}

model_ir::CrystalBehavior toIr(Context&, const model_api::CrystalBehavior& behavior) {
    const auto& [dSpacing2, unitCellVolume, offsetAngle, structureFactorReF0, structureFactorImF0, structureFactorReFH, structureFactorImFH,
                 structureFactorReFHC, structureFactorImFHC] = behavior;
    return model_ir::CrystalBehavior{
        .dSpacing2            = dSpacing2,
        .unitCellVolume       = unitCellVolume,
        .offsetAngle          = offsetAngle,
        .structureFactorReF0  = structureFactorReF0,
        .structureFactorImF0  = structureFactorImF0,
        .structureFactorReFH  = structureFactorReFH,
        .structureFactorImFH  = structureFactorImFH,
        .structureFactorReFHC = structureFactorReFHC,
        .structureFactorImFHC = structureFactorImFHC,
    };
}

model_ir::Behavior toIr(Context& ctx, const model_api::Behavior& behavior) {
    static_assert(std::variant_size_v<model_api::Behavior> == 7 && std::variant_size_v<model_ir::Behavior> == 7);
    return std::visit([&](const auto& b) -> model_ir::Behavior { return toIr(ctx, b); }, behavior);
}

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

model_ir::SurfaceElement toIr(Context& ctx, const model_api::SurfaceElement& element) {
    const auto& [globalTransform, area, curvature, slopeError, behavior] = element;
    return model_ir::SurfaceElement{
        .globalTransform = globalTransform,
        .area            = toIr(ctx, area),
        .curvature       = toIr(ctx, curvature),
        .slopeError      = toIr(ctx, slopeError),
        .behavior        = toIr(ctx, behavior),
    };
}

//////////////////////////////////////////////////////////////
// source building blocks
//////////////////////////////////////////////////////////////

model_ir::UniformDistribution toIr(Context&, const model_api::UniformDistribution& dist) {
    const auto& [center, width] = dist;
    return model_ir::UniformDistribution{.center = center, .width = width};
}

model_ir::GaussianDistribution toIr(Context&, const model_api::GaussianDistribution& dist) {
    const auto& [mean, standardDeviation] = dist;
    return model_ir::GaussianDistribution{.mean = mean, .standardDeviation = standardDeviation};
}

model_ir::WeightedValuesDistribution::Weights toIr(Context&, const model_api::WeightedValuesDistribution::Weighted& weights) {
    const auto& [weightValues, smooth] = weights;
    return model_ir::WeightedValuesDistribution::Weights{.values = weightValues, .smooth = smooth};
}

model_ir::WeightedValuesDistribution toIr(Context& ctx, const model_api::WeightedValuesDistribution& dist) {
    const auto& [values, weights] = dist;
    return model_ir::WeightedValuesDistribution{
        .values  = values,
        .weights = weights ? std::optional(toIr(ctx, *weights)) : std::nullopt,
    };
}

model_ir::Distribution toIr(Context& ctx, const model_api::Distribution& dist) {
    static_assert(std::variant_size_v<model_api::Distribution> == 4 && std::variant_size_v<model_ir::Distribution> == 4);
    return std::visit([&](const auto& d) -> model_ir::Distribution { return toIr(ctx, d); }, dist);
}

template <std::size_t N>
std::array<model_ir::Distribution, N> toIr(Context& ctx, const std::array<model_api::Distribution, N>& dists) {
    std::array<model_ir::Distribution, N> result;
    for (std::size_t i = 0; i < N; ++i) result[i] = toIr(ctx, dists[i]);
    return result;
}

/// a distribution of a product source, which steps along the source's dimension `dimension`. Its couplingId is
/// resolved into `dimension` by productDimensions
model_ir::ProductDistribution toIr(const model_api::ProductDistribution& dist, const int dimension) {
    static_assert(std::variant_size_v<model_api::ProductDistribution> == 3 && std::variant_size_v<model_ir::ProductDistribution> == 3);
    return std::visit(overload{
                          [](const double d) -> model_ir::ProductDistribution { return d; },
                          [&](const model_api::ValuesDistribution& d) -> model_ir::ProductDistribution {
                              const auto& [couplingId, values] = d;
                              return model_ir::ValuesDistribution{.values = values, .dimension = dimension};
                          },
                          [&](const model_api::LinSpaceDistribution& d) -> model_ir::ProductDistribution {
                              const auto& [couplingId, from, to, numSamples] = d;
                              return model_ir::LinSpaceDistribution{.from = from, .to = to, .numSamples = numSamples, .dimension = dimension};
                          },
                      },
                      dist);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

model_ir::PointSource toIr(Context& ctx, const model_api::PointSource& source) {
    const auto& [globalTransform, numRays, originShiftAlongDirection, rayOrigin, rayAngle, rayEnergy, polarization] = source;
    return model_ir::PointSource{
        .globalTransform           = globalTransform,
        .numRays                   = numRays,
        .originShiftAlongDirection = originShiftAlongDirection,
        .rayOrigin                 = toIr(ctx, rayOrigin),
        .rayAngle                  = toIr(ctx, rayAngle),
        .rayEnergy                 = toIr(ctx, rayEnergy),
        .polarization              = polarization,
    };
}

/// resolves the couplings into dimensions, see model_api::ProductSource
model_ir::ProductSource toIr(Context&, const model_api::ProductSource& source) {
    const auto& [globalTransform, numRaysPerCombination, originShiftAlongDirection, rayOrigin, rayAngle, rayEnergy, polarization] = source;
    const auto dims = detail::productDimensions(source);

    return model_ir::ProductSource{
        .globalTransform           = globalTransform,
        .numRaysPerCombination     = numRaysPerCombination,
        .originShiftAlongDirection = originShiftAlongDirection,
        .rayOrigin                 = {toIr(rayOrigin[0], dims.dimensionOf[0]), toIr(rayOrigin[1], dims.dimensionOf[1]),
                                      toIr(rayOrigin[2], dims.dimensionOf[2])},
        .rayAngle                  = {toIr(rayAngle[0], dims.dimensionOf[3]), toIr(rayAngle[1], dims.dimensionOf[4])},
        .rayEnergy                 = toIr(rayEnergy, dims.dimensionOf[5]),
        .polarization              = polarization,
        .dimensionSizes            = dims.sizes,
        .numRays                   = source.numRays(),
    };
}

model_ir::UndulatorSigmaType toIr(const model_api::UndulatorSigmaType type) {
    switch (type) {
        case model_api::UndulatorSigmaType::Standard:
            return model_ir::UndulatorSigmaType::Standard;
        case model_api::UndulatorSigmaType::Accurate:
            return model_ir::UndulatorSigmaType::Accurate;
    }
    throw InvalidInputError() << "invalid UndulatorSigmaType " << static_cast<int>(type);
}

model_ir::SimpleUndulatorSource toIr(Context&, const model_api::SimpleUndulatorSource& source) {
    const auto& [globalTransform, numRays, undulatorSigmaType, undulatorLength, electronSigmaX, electronSigmaXs, electronSigmaY, electronSigmaYs,
                 depth, photonEnergy, polarization] = source;
    return model_ir::SimpleUndulatorSource{
        .globalTransform    = globalTransform,
        .numRays            = numRays,
        .undulatorSigmaType = toIr(undulatorSigmaType),
        .undulatorLength    = undulatorLength,
        .electronSigmaX     = electronSigmaX,
        .electronSigmaXs    = electronSigmaXs,
        .electronSigmaY     = electronSigmaY,
        .electronSigmaYs    = electronSigmaYs,
        .depth              = depth,
        .photonEnergy       = photonEnergy,
        .polarization       = polarization,
    };
}

model_ir::ElectronEnergyOrientation toIr(const model_api::ElectronEnergyOrientation orientation) {
    switch (orientation) {
        case model_api::ElectronEnergyOrientation::Clockwise:
            return model_ir::ElectronEnergyOrientation::Clockwise;
        case model_api::ElectronEnergyOrientation::Counterclockwise:
            return model_ir::ElectronEnergyOrientation::Counterclockwise;
    }
    throw InvalidInputError() << "invalid ElectronEnergyOrientation " << static_cast<int>(orientation);
}

model_ir::DipoleSource toIr(Context&, const model_api::DipoleSource& source) {
    const auto& [globalTransform, numRays, bendingRadius, electronEnergyOrientation, width, height, electronEnergy, criticalEnergy, photonEnergy,
                 verticalElectronBeamDivergence, energySpread, horizontalDivergence] = source;
    return model_ir::DipoleSource{
        .globalTransform                = globalTransform,
        .numRays                        = numRays,
        .bendingRadius                  = bendingRadius,
        .electronEnergyOrientation      = toIr(electronEnergyOrientation),
        .width                          = width,
        .height                         = height,
        .electronEnergy                 = electronEnergy,
        .criticalEnergy                 = criticalEnergy,
        .photonEnergy                   = photonEnergy,
        .verticalElectronBeamDivergence = verticalElectronBeamDivergence,
        .energySpread                   = energySpread,
        .horizontalDivergence           = horizontalDivergence,
    };
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

model_ir::Object toIr(Context& ctx, const model_api::Object& object) {
    static_assert(std::variant_size_v<model_api::Object> == 5 && std::variant_size_v<model_ir::Object> == 5);
    return std::visit([&](const auto& o) -> model_ir::Object { return toIr(ctx, o); }, object);
}

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

model_ir::BakedMaterialSet toIr(Context ctx) {
    const auto& database = *getBuiltinScatteringFactorDatabase();
    const auto materials = ctx.releaseMaterials();

    auto entries = std::vector<MaterialRefractiveIndices>();
    entries.reserve(materials.size());
    for (const auto& material : materials) entries.push_back(database.getRefractiveIndices(material));

    return model_ir::BakedMaterialSet{
        .entries = std::move(entries),
    };
}

}  // namespace

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

model_ir::Beamline toIr(const model_api::Beamline& beamline) {
    Context ctx;

    std::vector<model_ir::Object> objects;
    const auto& [apiObjects] = beamline;
    objects.reserve(apiObjects.size());
    for (const auto& object : apiObjects) objects.push_back(toIr(ctx, object));

    auto bakedMaterialSet = toIr(std::move(ctx));

    RAYX_VERB << "lowered to " << objects.size() << " object(s) and " << bakedMaterialSet.entries.size() << " material(s)";

    return model_ir::Beamline{
        .objects          = std::move(objects),
        .bakedMaterialSet = std::move(bakedMaterialSet),
    };
}

}  // namespace rayx::detail
