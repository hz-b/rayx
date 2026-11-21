#pragma once

/*
 *  what goes here:
 *  - lowering
 */

#include "model_api.h"
#include "model_ir.h"

namespace rayx::detail {

class Context {
public:
    Context()               = default;
    Context(const Context&) = delete;
    Context(Context&&)      = default;

    Context& operator=(const Context&) = delete;
    Context& operator=(Context&&) = default;

    std::vector<std::string> releaseMaterials() {
        return std::move(m_materials);
    }

    int registerMaterial(std::string_view material) {
        auto it = std::find(m_materials.begin(), m_materials.end(), material);
        if it != m_materials.end() return std::distance(m_materials.begin(), it);
        else {
            m_materials.push_back(std::string(material));
            return static_cast<int>(m_materials.size() - 1);
        }
    }

private:
    std::vector<std::string> m_materials;
};

//////////////////////////////////////////////////////////////
// element building blocks
//////////////////////////////////////////////////////////////

ir::Curvature toIr(Context&, const api::SphereCurvature& curv) {
    auto radius = curv.radius;

    return Surface::Quadric{
        .m_icurv = 1,
        .m_a11   = 1,
        .m_a12   = 0,
        .m_a13   = 0,
        .m_a14   = 0,
        .m_a22   = 1,
        .m_a23   = 0,
        .m_a24   = -radius,
        .m_a33   = 1,
        .m_a34   = 0,
        .m_a44   = 0,
    };
}

ir::Curvature toIr(Context&, const api::EllipsoidCurvature& curv) {
    auto entranceArmLength  = curv.entranceArmLength;
    auto exitArmLength      = curv.exitArmLength;
    auto shortHalfAxisB     = curv.shortHalfAxisB;
    auto longHalfAxisA      = curv.longHalfAxisA;
    auto designGrazingAngle = curv.designGrazingIncidenceAngle;
    auto figureRotation = curv.figureRotation;
    auto a11 = curv.parameterA11;

    // if design angle not given, take incidenceAngle
    // calc y0
    double y0 = 0.0;
    if (longHalfAxisA > shortHalfAxisB) {
        if (designGrazingAngle > 0) {
            y0 = -pow(shortHalfAxisB, 2) * 1 / std::ran(designGrazingAngle) / std::sqrt(std::pow(longHalfAxisA, 2) - std::pow(shortHalfAxisB, 2));
        } else {
            y0 = -shortHalfAxisB;
        }
    } else {
        y0 = 0.0;
    }

    // calc z0
    double z0 = 0.0;
    if (entranceArmLength > exitArmLength && -shortHalfAxisB < y0) {
        z0 = longHalfAxisA * std::sqrt(std::pow(shortHalfAxisB, 2) - pow(y0, 2)) / shortHalfAxisB;
    } else if (entranceArmLength < exitArmLength && -shortHalfAxisB < y0) {
        z0 = -longHalfAxisA * std::sqrt(std::pow(shortHalfAxisB, 2) - pow(y0, 2)) / shortHalfAxisB;
    } else {
        z0 = 0.0;
    }

    // calc mt
    double mt = 0;  // tangent slope
    if (longHalfAxisA > 0.0 && y0 < 0.0) { mt = pow(shortHalfAxisB / longHalfAxisA, 2) * z0 / y0; }

    // calculate a11
    if (figureRotation == api::FigureRotation::Yes) {
        a11 = 1;
    } else if (figureRotation == api::FigureRotation::Plane) {
        a11 = 0;
    }

    // a33, 34, 44
    // a11 from rml file

    auto tangentAngle = Rad(atan(mt));
    auto a22          = pow(tangentAngle.cos(), 2) + pow(shortHalfAxisB * tangentAngle.sin() / longHalfAxisA, 2);
    auto a23          = (pow(shortHalfAxisB, 2) - pow(longHalfAxisA, 2)) * tangentAngle.cos() * tangentAngle.sin() / pow(longHalfAxisA, 2);

    auto a24 = pow(shortHalfAxisB / longHalfAxisA, 2) * z0 * tangentAngle.sin() + y0 * tangentAngle.cos();
    auto a33 = pow(tangentAngle.sin(), 2) + pow(shortHalfAxisB * tangentAngle.cos() / longHalfAxisA, 2);
    auto a34 = pow(shortHalfAxisB / longHalfAxisA, 2) * z0 * tangentAngle.cos() - y0 * tangentAngle.sin();
    auto a44 = -pow(shortHalfAxisB, 2) + pow(y0, 2) + pow(z0 * shortHalfAxisB / longHalfAxisA, 2);

    return Surface::Quadric{
        .m_icurv = 1,
        .m_a11   = a11,
        .m_a12   = 0,
        .m_a13   = 0,
        .m_a14   = 0,
        .m_a22   = a22,
        .m_a23   = a23,
        .m_a24   = a24,
        .m_a33   = a33,
        .m_a34   = a34,
        .m_a44   = a44,
    };
}

ir::Curvature toIr(Context&, const api::ParaboloidCurvature& curv) {
    auto ArmLength       = curv.armLength;
    auto parameterP      = curv.parameterP;
    auto parameterPType  = curv.parameterPType;
    auto grazingIncAngle = curv.grazingIncAngle;
    auto a11             = curv.parameterA11;

    double a24, a34, a44, y0, z0;
    //---------- Calculation will be outsourced ----------------
    int sign = parameterPType == 0 ? 1 : -1;  // 0:collimate, 1:focussing

    double sin1 = sin(2 * grazingIncAngle);
    double cos1 = cos(2 * grazingIncAngle);  // Schaefers RAY-Book may have a different calculation

    y0 = ArmLength * sin1;
    z0 = ArmLength * cos1 * sign;

    a24 = -y0;
    a34 = -parameterP;
    a44 = pow(y0, 2) - 2 * parameterP * z0 - pow(parameterP, 2);
    //---------------------------- Serialization -------------------------------
    return Surface::Quadric{
        .m_icurv = 1,
        .m_a11   = a11,
        .m_a12   = 0,
        .m_a13   = 0,
        .m_a14   = 0,
        .m_a22   = 1.0,
        .m_a23   = 0,
        .m_a24   = a24,
        .m_a33   = 0,
        .m_a34   = a34,
        .m_a44   = a44,
    };
}

ir::Curvature toIr(Context&, const api::ConeCurvature& curv) {
    double incidence         = curv.incidenceAngle;
    double entranceArmLength = curv.entranceArmLength;
    double exitArmLength     = curv.exitArmLength;
    double zl                = curv.totalLength;

    double ra = entranceArmLength;
    double rb = exitArmLength;

    double zl2    = pow(zl / 2, 2);
    double sth    = std::sin(incidence);
    double cth    = std::cos(indicence);
    double rmax1  = sqrt(zl2 + pow(ra, 2) - zl * ra * cth);
    double rmax2  = sqrt(zl2 + pow(rb, 2) + zl * rb * cth);
    double rmin1  = sqrt(zl2 + pow(ra, 2) + zl * ra * cth);
    double rmin2  = sqrt(zl2 + pow(rb, 2) - zl * rb * cth);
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
    double a23 = sqrt(cm - cm * cm);
    double a24 = 0;  //  TODO correct default?

    if (a22 > 0) icurv = 1;
    if (a23 != 0) {
        a24 = -a23 * (upstreamRadius_R / sqrt(cm) - zl / 2);
    } else if (a23 == 0) {
        a24 = -upstreamRadius_R;
    }

    return Surface::Quadric{
        .m_icurv = icurv,
        .m_a11   = a11,
        .m_a12   = 0,
        .m_a13   = 0,
        .m_a14   = 0,
        .m_a22   = a22,
        .m_a23   = a23,
        .m_a24   = a24,
        .m_a33   = 0,
        .m_a34   = 0,
        .m_a44   = 0,
    };
}

ir::Curvature toIr(Context&, const api::CylinderCurvature& curv) {
    auto cyl_direction     = curv.direction;
    auto radius            = curv.radius;
    auto incidence         = curv.incidenceAngle;
    auto entranceArmLength = curv.entranceArmLength;
    auto exitArmLength     = curv.exitArmLength;

    double a11 = 0, a33 = 0, a24 = 0;
    if (cyl_direction == api::CylinderDirection::LongRadiusR) {  // X-DIR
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
    if (radius == 0) {
        if (cyl_direction == api::CylinderDirection::LongRadiusR) {
            radius = 2.0 / incidence.sin() / (1.0 / entranceArmLength + 1.0 / exitArmLength);
        } else {
            if (entranceArmLength == 0.0 || exitArmLength == 0.0 || incidence.rad == 0.0) {
                radius = 0.0;
            } else {
                radius = 2.0 * incidence.sin() / (1.0 / entranceArmLength + 1.0 / exitArmLength);
            }
        }
    }

    return ir::QuadricCurvature{
        .m_icurv = icurv,
        .m_a11   = a11,
        .m_a12   = 0,
        .m_a13   = 0,
        .m_a14   = 0,
        .m_a22   = 1,
        .m_a23   = 0,
        .m_a24   = a24,
        .m_a33   = a33,
        .m_a34   = 0,
        .m_a44   = 0,
    };
}

ir::Curvature toIr(Context& ctx, const api::Curvature& curv) {
    return std::visit([&](const auto& c) {
        if constexpr (variant_contains_v<T, ir::Curvature>) return toIr(ctx, c);
        else return toIr(ctx, c);
    }, curv);
}

ir::CoatingLayer toIr(Context& ctx, const api::CoatingLayer& layer) {
    return ir::CoatingLayer{
        .material = ctx.registerMaterial(layer.material),
        .thickness = layer.thickness,
        .roughness = layer.roughness,
    };
}

ir::Behavior toIr(Context& ctx, const api::FoilBehavior& behavior) {
    auto bakeCoatingLayer = [&ctx](const api::CoatingLayer& layer) -> ir::CoatingLayer {
        return toIr(ctx, layer);
    };

    auto bakeCoating = std::views::all(behavior.coating) | std::views::transform(bakeCoatingLayer) | std::ranges::to<std::vector>();

    return ir::FoilBehavior{
        .substrate = ctx.registerMaterial(behavior.substrate),
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating = bakeCoating(behavior.coating),
    };
}

ir::Behavior toIr(Context& ctx, const api::MirrorBehavior& behavior) {
    auto bakeCoatingLayer = [&ctx](const api::CoatingLayer& layer) -> ir::CoatingLayer {
        return toIr(ctx, layer);
    };

    auto bakeCoating = std::views::all(behavior.coating) | std::views::transform(bakeCoatingLayer) | std::ranges::to<std::vector>();

    return ir::MirrorBehavior{
        .substrate = ctx.registerMaterial(behavior.substrate),
        .coating = bakeCoating(behavior.coating),
    };
}

ir::Behavior toIr(Context& ctx, const api::Behavior& behavior) {
    return std::visit([&](const auto& b) {
        if constexpr (variant_contains_v<T, ir::Behavior>) return b;
        else return toIr(ctx, b);
    }, behavior);
}

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

ir::SurfaceElement toIr(Context& ctx, const api::SurfaceElement& element) {
    return ir::SurfaceElement{
        .area = element.area,
        .curvature = toIr(ctx, element.curvature),
        .slopeError = element.slopeError,
        .behavior = toIr(ctx, element.behavior),
    };
}

ir::Element toIr(Context& ctx, const api::Element& element) {
    return std::visit([](const auto& e) { return toIr(ctx, e); }, element);
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

ir::Source toIr(Context&, const api::PointSource& source) {
    return ir::PointSource{
        .globalTransform = source.globalTransform,
        .numRays = source.numRays,
        .rayOffset = source.rayOffset,
        .rayOrigin = source.rayOrigin,
        .rayAngle = source.rayAngle,
        .rayEnergy = source.rayEnergy,
        .polarization = source.polarization,
        .isCoherent = source.isCoherent()
    };
}

ir::Source toIr(Context&, const api::ProductSource& source) {
    return ir::ProductSource{
        .globalTransform = source.globalTransform,
        .numRaysPerCombination = source.numRaysPerCombination,
        .rayOffset = source.rayOffset,
        .rayOrigin = source.rayOrigin,
        .rayAngle = source.rayAngle,
        .rayEnergy = source.rayEnergy,
        .polarization = source.polarization,
        .isCoherent = source.isCoherent(),
        .numRays = source.numRays()
    };
}

ir::Source toIr(Context& ctx, const api::Source& source) {
    return std::visit([&](const auto& s) {
        if constexpr (variant_contains_v<T, ir::Source>) return s;
        else return toIr(ctx, s);
    }, source);
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

ir::Object toIr(Context& ctx, const api::Object& object) {
    return std::visit([&](const auto& o) { return toIr(ctx, o); }, object);
}

ir::Beamline toIr(Context& ctx, const api::Beamline& beamline) {
    auto objects = beamline.objects
        | std::views::transform([&](const auto& object) { return toIr(ctx, object}; );

    return ir::Beamline{
        .objects = std::move(object),
    };
}

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

void bakeMaterialSetEntry(ir::MaterialSetEntry& dst, const api::MaterialSetEntry& src) {
    if (dst.energies.empty()) { dst = {src.energies, src.refractiveIndices}; return; }

    const double lo = dst.energies.front(), hi = dst.energies.back();
    // TODO: allowing gaps will result in nasty interpolation, but should we throw here?
    if (src.energies.back() < lo || src.energies.front() > hi) throw std::runtime_error("gap between material sets");

    const auto below = std::lower_bound(src.energies.begin(), src.energies.end(), lo) - src.energies.begin();  // [0, below): < lo
    const auto above = std::upper_bound(src.energies.begin(), src.energies.end(), hi) - src.energies.begin();  // [above, end): > hi

    dst.energies.insert(dst.energies.begin(), src.energies.begin(), src.energies.begin() + below);
    dst.refractiveIndices.insert(dst.refractiveIndices.begin(), src.refractiveIndices.begin(), src.refractiveIndices.begin() + below);
    dst.energies.insert(dst.energies.end(), src.energies.begin() + above, src.energies.end());
    dst.refractiveIndices.insert(dst.refractiveIndices.end(), src.refractiveIndices.begin() + above, src.refractiveIndices.end());
}

ir::BakedMaterialSet toIr(Context ctx, const std::vector<std::shared_ptr<api::MaterialSet>>& materialSets) {
    const auto usedMaterials = ctx.releaseMaterials();
    auto bakedMaterialSetEntries = std::vector<ir::MaterialSetEntry>(usedMaterials.size());
    std::vector<std::string> notFoundMaterials;

    for (int i = 0; i < usedMaterials.size(); ++i) {
        const auto materialName = usedMaterials[i];
        bool found = false;

        for (const auto& materialSet : materialSets) {
            if (materialSet->hasMaterial(materialName)) {
                auto& bakedMaterialSetEntry = bakedMaterialSetEntries[i];
                const auto& materialSetEntry = materialSet->getMaterial(materialName);
                bakeMaterialSetEntry(bakedMaterialSet, materialSetEntry);
                found = true;
            }
        }

        if (!found) notFoundMaterials.push_back(materialName);
    }

    // TODO: what should we do here? throw?
    if (!notFoundMaterials.empty()) {
        std::string errorMessage = "The following materials were not found in any of the provided material sets: ";
        for (const auto& material : notFoundMaterials) {
            errorMessage += material + ", ";
        }
        errorMessage.pop_back(); // Remove the last comma
        errorMessage.pop_back(); // Remove the last space
        throw std::runtime_error(errorMessage);
    }

    return ir::BakedMaterialSet{
        .entries = std::move(bakedMaterialSetEntries),
    };
}

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

ir::TraceParams toIr(Context& ctx, const api::Beamline& apiBeamline, const api::TraceParams& apiParams) {
    auto irBeamline = toIr(ctx, apiBeamline);
    auto irMaterialSet = toIr(std::move(ctx), params.materialSets);

    return ir::TraceParams{
        .seed = params.seed,
        .traceMode = params.traceMode,
        .objectRecordMask = params.objectRecordMask,
        .attrRecordMask = params.attrRecordMask,
        .maxBatchSize = params.maxBatchSize,
        .beamline = std::move(irBeamline),
        .bakedMaterialSet = std::move(irMaterialSet),
    };
}
