#include "rayx/detail/Tracer/Kernel/Elements/AreaFns.h"

#include <variant>

#include "rayx/detail/Tracer/Kernel/Throw.h"

namespace rayx::detail::kernel {

namespace {
// Adding an alternative to Area must break the chains below rather than fall through them. Without
// std::visit there is no exhaustiveness check, so this stands in for one.
static_assert(std::variant_size_v<model_core::Area> == 4, "an alternative was added to Area -- extend the dispatch in AreaFns.cpp");
}  // namespace

ALPAKA_FN_ACC
bool inArea(const model_core::Area& __restrict area, const double x, const double z) {
    if (std::holds_alternative<model_core::UnlimitedArea>(area)) return true;

    if (const auto* rect = std::get_if<model_core::RectArea>(&area)) {
        const double x_min = -rect->width / 2.0;
        const double x_max = rect->width / 2.0;
        const double z_min = -rect->height / 2.0;
        const double z_max = rect->height / 2.0;

        return !(x <= x_min || x >= x_max || z <= z_min || z >= z_max);
    }

    if (const auto* trapezoid = std::get_if<model_core::TrapezoidArea>(&area)) {
        // Check point is within the trapezoid
        const auto P = glm::dvec2(x, z);

        // A, B, C, D are the four points on the trapezoid.
        //
        //    A--B    //
        //   /    \   //
        //  C------D  //
        const auto A = glm::dvec2(-trapezoid->topWidth / 2.0, -trapezoid->height / 2.0);
        const auto B = glm::dvec2(trapezoid->topWidth / 2.0, -trapezoid->height / 2.0);
        const auto C = glm::dvec2(trapezoid->bottomWidth / 2.0, trapezoid->height / 2.0);
        const auto D = glm::dvec2(-trapezoid->bottomWidth / 2.0, trapezoid->height / 2.0);

        const glm::dvec2 PmA = P - A;
        const glm::dvec2 BmA = B - A;
        const glm::dvec2 PmD = P - D;
        const glm::dvec2 CmD = C - D;
        const glm::dvec2 DmA = D - A;
        const glm::dvec2 PmB = P - B;
        const glm::dvec2 CmB = C - B;

        const double l1 = (PmA.x * BmA.y - PmA.y * BmA.x) * (PmD.x * CmD.y - PmD.y * CmD.x);
        const double l2 = (PmA.x * DmA.y - PmA.y * DmA.x) * (PmB.x * CmB.y - PmB.y * CmB.x);
        return l1 < 0 && l2 < 0;
    }

    if (const auto* ellipse = std::get_if<model_core::EllipseArea>(&area)) {
        const double radius_x = ellipse->horizontalDiameter / 2.0;
        const double radius_z = ellipse->verticalDiameter / 2.0;
        const double val1     = x / radius_x;
        const double val2     = z / radius_z;
        const double rd2      = val1 * val1 + val2 * val2;
        return rd2 <= 1.0;
    }

    RAYX_DETAIL_KERNEL_THROW("invalid area type in inArea!");
    return false;
}

ALPAKA_FN_ACC
glm::dmat4 keyAreaPoints(const model_core::Area& __restrict area) {
    if (std::holds_alternative<model_core::UnlimitedArea>(area)) {
        const double inf = 1e100;
        return glm::dmat4(glm::dvec4(inf, 0.0, inf, 0.0),    // Top-right
                          glm::dvec4(-inf, 0.0, -inf, 0.0),  // Bottom-left
                          glm::dvec4(-inf, 0.0, inf, 0.0),   // Top-left
                          glm::dvec4(inf, 0.0, -inf, 0.0)    // Bottom-right
        );
    }

    if (const auto* rect = std::get_if<model_core::RectArea>(&area)) {
        const double w = rect->width / 2.0;
        const double l = rect->height / 2.0;
        return glm::dmat4(glm::dvec4(w, 0.0, l, 0.0),    // Top-right
                          glm::dvec4(-w, 0.0, -l, 0.0),  // Bottom-left
                          glm::dvec4(-w, 0.0, l, 0.0),   // Top-left
                          glm::dvec4(w, 0.0, -l, 0.0)    // Bottom-right
        );
    }

    if (const auto* trapezoid = std::get_if<model_core::TrapezoidArea>(&area)) {
        const auto A = glm::dvec2(-trapezoid->topWidth / 2.0, -trapezoid->height / 2.0);
        const auto B = glm::dvec2(trapezoid->topWidth / 2.0, -trapezoid->height / 2.0);
        const auto C = glm::dvec2(trapezoid->bottomWidth / 2.0, trapezoid->height / 2.0);
        const auto D = glm::dvec2(-trapezoid->bottomWidth / 2.0, trapezoid->height / 2.0);

        return glm::dmat4(glm::dvec4(B[0], 0.0, B[1], 0.0),  // Top-right
                          glm::dvec4(A[0], 0.0, A[1], 0.0),  // Bottom-left
                          glm::dvec4(D[0], 0.0, D[1], 0.0),  // Top-left
                          glm::dvec4(C[0], 0.0, C[1], 0.0)   // Bottom-right
        );
    }

    if (const auto* ellipse = std::get_if<model_core::EllipseArea>(&area)) {
        const double rx = ellipse->horizontalDiameter / 2.0;
        const double rz = ellipse->verticalDiameter / 2.0;
        return glm::dmat4(glm::dvec4(rx, 0.0, 0.0, 0.0),   // Right
                          glm::dvec4(0.0, 0.0, rz, 0.0),   // Top
                          glm::dvec4(-rx, 0.0, 0.0, 0.0),  // Left
                          glm::dvec4(0.0, 0.0, -rz, 0.0)   // Bottom
        );
    }

    RAYX_DETAIL_KERNEL_THROW("invalid area type in keyAreaPoints!");
    return glm::dmat4(0.0);
}

ALPAKA_FN_ACC
glm::dvec2 areaBoundingBox(const model_core::Area& __restrict area) {
    auto ret             = glm::dvec2(0.0, 0.0);
    const auto keypoints = keyAreaPoints(area);
    for (int i = 0; i < 4; i++) {
        const double x = glm::abs(keypoints[i][0]) * 2.0;
        const double z = glm::abs(keypoints[i][2]) * 2.0;
        if (x > ret[0]) ret[0] = x;
        if (z > ret[1]) ret[1] = z;
    }
    return ret;
}

ALPAKA_FN_ACC
void assertAreaSubset(const model_core::Area& __restrict a1, const model_core::Area& __restrict a2) {
    const auto keypoints = keyAreaPoints(a1);
    for (int i = 0; i < 4; i++) {
        const double x = keypoints[i][0];
        const double z = keypoints[i][2];
        RAYX_DETAIL_KERNEL_ASSERT(inArea(a2, x, z), "assertAreaSubset failed!");
    }
}

}  // namespace rayx::detail::kernel
