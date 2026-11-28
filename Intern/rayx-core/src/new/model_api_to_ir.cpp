#include "model_api_to_ir.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Error.h"
#include "Logging.h"

namespace rayx::detail {

namespace {

class Context {
  public:
    Context()               = default;
    Context(const Context&) = delete;
    Context(Context&&)      = default;

    Context& operator=(const Context&) = delete;
    Context& operator=(Context&&)      = default;

    std::vector<std::string> releaseMaterials() { return std::move(m_materials); }

    int registerMaterial(std::string_view material) {
        auto it = std::find(m_materials.begin(), m_materials.end(), material);
        if (it != m_materials.end())
            return static_cast<int>(std::distance(m_materials.begin(), it));
        else {
            m_materials.push_back(std::string(material));
            return static_cast<int>(m_materials.size() - 1);
        }
    }

  private:
    std::vector<std::string> m_materials;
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
    //---------------------------- Serialization -------------------------------
    return model_ir::QuadricCurvature{
        .icurv = 1,
        .a11   = a11,
        .a12   = 0,
        .a13   = 0,
        .a14   = 0,
        .a22   = 1.0,
        .a23   = 0,
        .a24   = a24,
        .a33   = 0,
        .a34   = a34,
        .a44   = a44,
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

model_ir::Curvature toIr(Context& ctx, const model_api::Curvature& curv) {
    return std::visit(
        [&]<typename T>(const T& c) -> model_ir::Curvature {
            if constexpr (variant_contains_v<T, model_ir::Curvature>)
                return c;
            else
                return toIr(ctx, c);
        },
        curv);
}

model_ir::CoatingLayer toIr(Context& ctx, const model_api::CoatingLayer& layer) {
    return model_ir::CoatingLayer{
        .thickness = layer.thickness,
        .roughness = layer.roughness,
        .material  = ctx.registerMaterial(layer.material),
    };
}

model_ir::Coating toIr(Context& ctx, const model_api::Coating& coating) {
    model_ir::Coating result;
    result.reserve(coating.size());
    for (const auto& layer : coating) result.push_back(toIr(ctx, layer));
    return result;
}

model_ir::Behavior toIr(Context& ctx, const model_api::FoilBehavior& behavior) {
    return model_ir::FoilBehavior{
        .substrate          = ctx.registerMaterial(behavior.substrate),
        .substrateThickness = behavior.substrateThickness,
        .substrateRoughness = behavior.substrateRoughness,
        .coating            = toIr(ctx, behavior.coating),
    };
}

model_ir::Behavior toIr(Context& ctx, const model_api::MirrorBehavior& behavior) {
    return model_ir::MirrorBehavior{
        .substrate = ctx.registerMaterial(behavior.substrate),
        .coating   = toIr(ctx, behavior.coating),
    };
}

model_ir::Behavior toIr(Context& ctx, const model_api::Behavior& behavior) {
    return std::visit(
        [&]<typename T>(const T& b) -> model_ir::Behavior {
            if constexpr (variant_contains_v<T, model_ir::Behavior>)
                return b;
            else
                return toIr(ctx, b);
        },
        behavior);
}

//////////////////////////////////////////////////////////////
// elements
//////////////////////////////////////////////////////////////

model_ir::SurfaceElement toIr(Context& ctx, const model_api::SurfaceElement& element) {
    return model_ir::SurfaceElement{
        .globalTransform = element.globalTransform,
        .area            = element.area,
        .curvature       = toIr(ctx, element.curvature),
        .slopeError      = element.slopeError,
        .behavior        = toIr(ctx, element.behavior),
    };
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

model_ir::PointSource toIr(Context&, const model_api::PointSource& source) {
    return model_ir::PointSource{
        .globalTransform = source.globalTransform,
        .numRays         = source.numRays,
        .rayOffset       = source.rayOffset,
        .rayOrigin       = source.rayOrigin,
        .rayAngle        = source.rayAngle,
        .rayEnergy       = source.rayEnergy,
        .polarization    = source.polarization,
    };
}

model_ir::ProductSource toIr(Context&, const model_api::ProductSource& source) {
    return model_ir::ProductSource{.globalTransform       = source.globalTransform,
                             .numRaysPerCombination = source.numRaysPerCombination,
                             .rayOffset             = source.rayOffset,
                             .rayOrigin             = source.rayOrigin,
                             .rayAngle              = source.rayAngle,
                             .rayEnergy             = source.rayEnergy,
                             .polarization          = source.polarization,
                             .numRays               = source.numRays()};
}

//////////////////////////////////////////////////////////////
// beamline
//////////////////////////////////////////////////////////////

model_ir::Object toIr(Context& ctx, const model_api::Object& object) {
    return std::visit(
        [&]<typename T>(const T& o) -> model_ir::Object {
            if constexpr (variant_contains_v<T, model_ir::Object>)
                return o;
            else
                return toIr(ctx, o);
        },
        object);
}

model_ir::Beamline toIr(Context& ctx, const model_api::Beamline& beamline) {
    std::vector<model_ir::Object> objects;
    objects.reserve(beamline.objects.size());
    for (const auto& object : beamline.objects) objects.push_back(toIr(ctx, object));

    return model_ir::Beamline{
        .objects = std::move(objects),
    };
}

//////////////////////////////////////////////////////////////
// materials
//////////////////////////////////////////////////////////////

void bakeMaterialSetEntry(model_ir::MaterialSetEntry& dst, const common::MaterialSetEntry& src) {
    // TODO: materials need validation. passing an empty src will result in UB here, since src.energies.back() is called.

    if (dst.energies.empty()) {
        dst = {src.energies, src.refractiveIndices};
        return;
    }

    const double lo = dst.energies.front(), hi = dst.energies.back();
    // TODO: allowing gaps will result in nasty interpolation, but should we throw here?
    if (src.energies.back() < lo || src.energies.front() > hi)
        throw common::InvalidInputError() << "gap between material sets: [" << src.energies.front() << ", " << src.energies.back()
                                       << "] eV does not meet the already baked [" << lo << ", " << hi << "] eV";

    const auto below = std::lower_bound(src.energies.begin(), src.energies.end(), lo) - src.energies.begin();  // [0, below): < lo
    const auto above = std::upper_bound(src.energies.begin(), src.energies.end(), hi) - src.energies.begin();  // [above, end): > hi

    dst.energies.insert(dst.energies.begin(), src.energies.begin(), src.energies.begin() + below);
    dst.refractiveIndices.insert(dst.refractiveIndices.begin(), src.refractiveIndices.begin(), src.refractiveIndices.begin() + below);
    dst.energies.insert(dst.energies.end(), src.energies.begin() + above, src.energies.end());
    dst.refractiveIndices.insert(dst.refractiveIndices.end(), src.refractiveIndices.begin() + above, src.refractiveIndices.end());
}

model_ir::BakedMaterialSet toIr(Context ctx, const std::vector<std::shared_ptr<common::MaterialSet>>& materialSets) {
    const auto usedMaterials     = ctx.releaseMaterials();
    auto bakedMaterialSetEntries = std::vector<model_ir::MaterialSetEntry>(usedMaterials.size());
    std::vector<std::string> notFoundMaterials;

    for (size_t i = 0; i < usedMaterials.size(); ++i) {
        const auto& materialName = usedMaterials[i];
        bool found               = false;

        for (const auto& materialSet : materialSets) {
            if (materialSet->hasMaterial(materialName)) {
                auto& bakedMaterialSetEntry  = bakedMaterialSetEntries[i];
                const auto& materialSetEntry = materialSet->getMaterial(materialName);
                bakeMaterialSetEntry(bakedMaterialSetEntry, materialSetEntry);
                found = true;
            }
        }

        if (!found) notFoundMaterials.push_back(materialName);
    }

    // TODO: what should we do here? throw?
    if (!notFoundMaterials.empty()) {
        auto names = std::string();
        for (const auto& material : notFoundMaterials) names += (names.empty() ? "" : ", ") + material;
        throw common::InvalidInputError() << "the following materials were not found in any of the provided material sets: " << names;
    }

    return model_ir::BakedMaterialSet{
        .entries = std::move(bakedMaterialSetEntries),
    };
}

}  // namespace

//////////////////////////////////////////////////////////////
// tacing
//////////////////////////////////////////////////////////////

model_ir::TraceParams toIr(const model_api::Beamline& apiBeamline, const model_api::TraceParams& apiParams) {
    RAYX_VERB << "lowering a beamline of " << apiBeamline.objects.size() << " object(s) with " << apiParams.materialSets.size() << " material set(s)";

    Context ctx;
    auto irBeamline    = toIr(ctx, apiBeamline);
    auto irMaterialSet = toIr(std::move(ctx), apiParams.materialSets);

    RAYX_VERB << "lowered to " << irBeamline.objects.size() << " object(s) and " << irMaterialSet.entries.size() << " material(s)";

    return model_ir::TraceParams{
        .seed             = apiParams.seed,
        .traceMode        = apiParams.traceMode,
        .objectRecordMask = apiParams.objectRecordMask,
        .attrRecordMask   = apiParams.attrRecordMask,
        .maxBatchSize     = apiParams.maxBatchSize,
        .bakedMaterialSet = std::move(irMaterialSet),
        .beamline         = std::move(irBeamline),
    };
}

}  // namespace rayx::detail
