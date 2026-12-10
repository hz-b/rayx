#include <gtest/gtest.h>

#include <cmath>

#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "support/Backends.h"
#include "support/DeviceRun.h"

using namespace rayx::test;
namespace kernel = rayx::detail::kernel;

namespace {

/// a unit direction from two angles, covering the sphere as i runs
ALPAKA_FN_ACC glm::dvec3 directionAt(const int i, const double offset) {
    const double theta = 0.1 + 2.9 * ((i * 37 + 11) % 100) / 100.0 + offset;
    const double phi   = 6.2 * ((i * 53 + 7) % 100) / 100.0 + offset;
    return glm::dvec3(std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta));
}

struct RotationResult {
    double intensityBefore, intensityAfter;
    double alongTo;         ///< |E . to| / |E| after the rotation
    double unchangedDelta;  ///< |rotate(E, d, d) - E|, the rotation onto the same direction
    double antiAlong;       ///< |E . (-from)| / |E| after rotating onto the opposite direction
};

/// a field perpendicular to `from`, rotated onto `to`, onto `from` itself, and onto `-from`
struct RotateAt {
    ALPAKA_FN_ACC RotationResult operator()(const int i) const {
        const auto from = directionAt(i, 0.0);
        const auto to   = directionAt(i + 17, 0.3);

        // two transverse unit vectors of `from`, and a complex field in their plane
        const auto helper = std::abs(from.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
        const auto u      = glm::normalize(glm::cross(from, helper));
        const auto w      = glm::cross(from, u);
        const auto a      = rayx::detail::complex::Complex(0.8, -0.3);
        const auto b      = rayx::detail::complex::Complex(-0.2, 0.5);
        const kernel::ElectricField field(a * u.x + b * w.x, a * u.y + b * w.y, a * u.z + b * w.z);

        const auto rotated   = kernel::rotateFieldWithDirection(field, from, to);
        const auto unchanged = kernel::rotateFieldWithDirection(field, from, from);
        const auto opposite  = kernel::rotateFieldWithDirection(field, from, -from);

        const auto dot  = [](const kernel::ElectricField e, const glm::dvec3 d) { return e.x * d.x + e.y * d.y + e.z * d.z; };
        const auto diff = unchanged - field;

        RotationResult r;
        r.intensityBefore = kernel::intensity(field);
        r.intensityAfter  = kernel::intensity(rotated);
        r.alongTo         = rayx::detail::complex::abs(dot(rotated, to)) / std::sqrt(r.intensityAfter);
        r.unchangedDelta  = std::sqrt(kernel::intensity(diff));
        r.antiAlong       = rayx::detail::complex::abs(dot(opposite, -from)) / std::sqrt(kernel::intensity(opposite));
        return r;
    }
};

}  // namespace

class Component_FieldRotation : public testing::TestWithParam<rayx::DeviceType> {};

/**
 *  rotateFieldWithDirection is a rotation: it keeps the intensity, turns a field transverse to `from` into one
 *  transverse to `to`, is the identity for from == to, and still gives a transverse field for opposite directions.
 *  Tolerances: a few ulp of unit quantities.
 */
TEST_P(Component_FieldRotation, IsARotationOntoTheNewDirection) {
    const int n    = 200;
    const auto res = runOnDevice<RotationResult>(GetParam(), RotateAt{}, n);
    for (int i = 0; i < n; ++i) {
        EXPECT_NEAR(res[i].intensityAfter, res[i].intensityBefore, 1e-14) << "at " << i;
        EXPECT_LT(res[i].alongTo, 1e-14) << "at " << i;
        EXPECT_LT(res[i].unchangedDelta, 1e-15) << "at " << i;
        EXPECT_LT(res[i].antiAlong, 1e-14) << "at " << i;
    }
}

INSTANTIATE_TEST_SUITE_P(, Component_FieldRotation, testing::ValuesIn(backends()), backendName);
