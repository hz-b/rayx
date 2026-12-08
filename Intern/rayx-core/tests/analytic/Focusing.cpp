#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "analytic/Optics.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::analytic;

namespace {

/// the transverse coordinates of every hit on the detector, object `objectId`: its local x (horizontal) and z
struct Spot {
    std::vector<double> x, z;
    std::vector<int> emission;  ///< the emission event of each hit's ray
};

Spot spotAt(const Rays& rays, const int objectId) {
    Spot spot;
    const auto emitted = emissionEventByPath(rays);
    for (const int i : eventsAt(rays, objectId)) {
        spot.x.push_back(rays.positionX[i]);
        spot.z.push_back(rays.positionZ[i]);
        spot.emission.push_back(emitted.at(rays.pathId[i]));
    }
    return spot;
}

SurfaceElement goldMirror(const glm::dmat4& transform, const Curvature& curvature, const Area& area) {
    return surface(transform, MirrorBehavior{materials::bulk::Au, {}}, curvature, area);
}

}  // namespace

class Analytic_Focusing : public testing::TestWithParam<DeviceType> {};

/**
 *  An ellipsoid of revolution images one focus onto the other without any aberration: every ray from F1 reflects
 *  through F2, since the sum of the distances to the foci is the same 2a at every point of the surface.
 *
 *  Source at F1, mirror centre at entranceArmLength r1 from it, hit at grazing angle theta; the image F2 then lies at
 *  exitArmLength r2 along the reflected chief ray, at elevation 2 theta. The standard ellipse parameters are
 *  a = (r1 + r2) / 2 and b = sqrt(r1 r2) sin theta (the ellipse's semi-minor axis, from the focal property
 *  b^2 = a^2 - c^2 with 4 c^2 = r1^2 + r2^2 + 2 r1 r2 cos 2 theta).
 *
 *  Rays with +-1 mrad of divergence would make a spot of about (r1 + r2) * 1 mrad / sqrt(3) = 1.7 mm rms on a flat
 *  mirror. The ellipsoid must collapse it onto F2: the rms radius about the nominal focus must be below 1e-6 mm, which
 *  leaves a relative error of 3e-10 on the 3000 mm path for the arithmetic, far above double precision.
 */
TEST_P(Analytic_Focusing, EllipsoidImagesFocusOntoFocus) {
    const double r1 = 2000, r2 = 1000, theta = 0.05;

    auto source     = pointSource(5000);
    source.rayAngle = {UniformDistribution{0.0, 2e-3}, UniformDistribution{0.0, 2e-3}};

    const EllipsoidCurvature ellipsoid{
        .entranceArmLength           = r1,
        .exitArmLength               = r2,
        .shortHalfAxisB              = std::sqrt(r1 * r2) * std::sin(theta),
        .longHalfAxisA               = (r1 + r2) / 2,
        .designGrazingIncidenceAngle = theta,
        .figureRotation              = FigureRotation::Yes,
        .parameterA11                = 1.0,
    };
    const glm::dvec3 mirrorPos(0, 0, r1);
    const auto mirror = goldMirror(mirrorAt(mirrorPos, theta), ellipsoid, RectArea{100, 100});
    const auto screen = detector(screenAt(mirrorPos + r2 * beamDirection(2 * theta), 2 * theta));

    const auto rays = trace(Beamline{{source, mirror, screen}}, GetParam());
    const auto spot = spotAt(rays, 2);
    ASSERT_GT(spot.x.size(), 4500u) << "a gold mirror at 50 mrad reflects nearly every ray at 100 eV";

    double sumSq = 0;
    for (size_t i = 0; i < spot.x.size(); ++i) sumSq += spot.x[i] * spot.x[i] + spot.z[i] * spot.z[i];
    const double rmsRadius = std::sqrt(sumSq / static_cast<double>(spot.x.size()));
    EXPECT_LT(rmsRadius, 1e-6) << "rms radius of the image about F2 [mm]";
}

/**
 *  A concave sphere of radius R at grazing incidence theta focuses a parallel beam meridionally at
 *  f_m = R sin(theta) / 2 (the Coddington equation 1/p + 1/q = 2 / (R sin theta) with p -> infinity).
 *
 *  A parallel beam of heights y0 in [-h, h] at the source lands on a screen at distance d from the mirror at
 *  u = (1 - d / f_m) y0 to first order, so the least squares slope du/dy0 is 1 at the mirror and vanishes at f_m; it
 *  changes by 1 for every f_m of distance, so |du/dy0| < 1e-3 places the focus within 0.1 % of f_m.
 *
 *  What remains at f_m is the sphere's meridional aberration for a collimated beam, even in y0: a ray hitting at
 *  l = y0 / sin theta from the centre misses by 3 l^2 cos(theta) / (2 R). An even term does not change the fitted slope
 *  (an exact trace of the circle gives 2.3e-5 with these numbers). Its rms over a uniform y0 is
 *  2 / (3 sqrt 5) * 3 cos(theta) h^2 / (2 R sin^2 theta) = 2.2e-4 mm for R = 2000 mm, theta = 0.1, h = 0.1 mm; the spot
 *  must not exceed 1.5 times that (the factor covers higher orders, which the exact trace puts at 1 %).
 */
TEST_P(Analytic_Focusing, SphereFocusesMeridionallyAtHalfRSinTheta) {
    const double R = 2000, theta = 0.1, h = 0.1, D = 1000;
    const double fm = R * std::sin(theta) / 2;

    auto source = pointSource(2000);
    // element by element: GCC 16 crashes (ICE in build_vec_init) on a braced list that uses a local constant
    source.rayOrigin[1] = UniformDistribution{0.0, 2 * h};

    const glm::dvec3 mirrorPos(0, 0, D);
    const auto mirror = goldMirror(mirrorAt(mirrorPos, theta), SphereCurvature{R}, RectArea{40, 40});
    const auto screen = detector(screenAt(mirrorPos + fm * beamDirection(2 * theta), 2 * theta));

    const auto rays = trace(Beamline{{source, mirror, screen}}, GetParam());
    const auto spot = spotAt(rays, 2);
    ASSERT_GT(spot.z.size(), 1900u);

    std::vector<double> y0;
    for (const int e : spot.emission) y0.push_back(rays.positionY[e]);

    EXPECT_LT(std::abs(fitSlope(y0, spot.z)), 1e-3) << "the meridional image of a parallel beam must lie at R sin(theta) / 2";

    const double aberrationRms = 2 / (3 * std::sqrt(5.0)) * 3 * std::cos(theta) * h * h / (2 * R * std::sin(theta) * std::sin(theta));
    EXPECT_LT(rms(spot.z), 1.5 * aberrationRms) << "meridional spot at f_m [mm]";
}

/**
 *  The same sphere focuses a parallel beam sagittally at f_s = R / (2 sin theta) (Coddington:
 *  1/p + 1/q = 2 sin(theta) / R). A beam spread horizontally, x0 in [-h, h], lands at u = (1 - d / f_s) x0 to first
 *  order; the slope du/dx0 must vanish at f_s to 1e-3, which places the sagittal focus within 0.1 %. An exact trace of
 *  the sphere gives a slope of 7e-8 there, so the bound is set by the claim, not by aberrations.
 */
TEST_P(Analytic_Focusing, SphereFocusesSagittallyAtRHalfOverSinTheta) {
    const double R = 2000, theta = 0.1, h = 0.1, D = 1000;
    const double fs = R / (2 * std::sin(theta));

    auto source = pointSource(2000);
    // element by element: GCC 16 crashes (ICE in build_vec_init) on a braced list that uses a local constant
    source.rayOrigin[0] = UniformDistribution{0.0, 2 * h};

    const glm::dvec3 mirrorPos(0, 0, D);
    const auto mirror = goldMirror(mirrorAt(mirrorPos, theta), SphereCurvature{R}, RectArea{40, 40});
    const auto screen = detector(screenAt(mirrorPos + fs * beamDirection(2 * theta), 2 * theta));

    const auto rays = trace(Beamline{{source, mirror, screen}}, GetParam());
    const auto spot = spotAt(rays, 2);
    ASSERT_GT(spot.x.size(), 1900u);

    std::vector<double> x0;
    for (const int e : spot.emission) x0.push_back(rays.positionX[e]);

    EXPECT_LT(std::abs(fitSlope(x0, spot.x)), 1e-3) << "the sagittal image of a parallel beam must lie at R / (2 sin theta)";
}

/**
 *  A paraboloid turns the rays from its focus into a parallel beam along its axis, exactly: this is the defining
 *  property of the parabola, so there is no aberration.
 *
 *  Source at the focus, mirror centre at armLength r from it, hit at grazing angle theta. In the polar form of the
 *  parabola about its focus, r = P / (1 - cos phi) with phi = 2 theta the angle between the chief ray and the axis, so
 *  the parabola parameter (y^2 = 2 P x) is P = 2 r sin^2 theta. The chief ray reflects to local (0, sin theta,
 *  cos theta), and with it every ray. Rays with +-1 mrad of divergence would leave a flat mirror with the same +-1 mrad;
 *  the paraboloid must leave every direction within 1e-9 rad of the axis, the precision of the arithmetic.
 */
TEST_P(Analytic_Focusing, ParaboloidCollimatesItsFocus) {
    const double r = 1000, theta = 0.05;

    const ParaboloidCurvature paraboloid{
        .armLength       = r,
        .parameterP      = 2 * r * std::sin(theta) * std::sin(theta),
        .parameterPType  = 0,  // assumed: 0 collimates the rays from the focus
        .grazingIncAngle = theta,
        .parameterA11    = 1.0,
    };
    const auto mirror = goldMirror(mirrorAt({0, 0, r}, theta), paraboloid, RectArea{100, 100});
    const glm::dvec3 axis(0, std::sin(theta), std::cos(theta));

    // the chief ray meets the mirror centre, the local origin, and leaves along the axis
    {
        const auto rays = trace(Beamline{{pointSource(1), mirror}}, GetParam());
        const auto hits = eventsAt(rays, 1);
        ASSERT_EQ(hits.size(), 1u) << "the chief ray must hit the mirror centre, armLength from the focus";
        EXPECT_LT(glm::length(position(rays, hits[0])), 1e-9) << "chief ray hit [mm]";
        EXPECT_LT(glm::length(direction(rays, hits[0]) - axis), 1e-9) << "chief ray direction";
    }

    auto source     = pointSource(2000);
    source.rayAngle = {UniformDistribution{0.0, 2e-3}, UniformDistribution{0.0, 2e-3}};
    const auto rays = trace(Beamline{{source, mirror}}, GetParam());
    const auto hits = eventsAt(rays, 1);
    ASSERT_EQ(hits.size(), 2000u) << "every ray of +-1 mrad lands within +-20 mm of the centre, on the mirror";

    double worst = 0;
    for (const int i : hits) worst = std::max(worst, glm::length(glm::cross(direction(rays, i), axis)));
    EXPECT_LT(worst, 1e-9) << "largest angle between an outgoing ray and the paraboloid's axis [rad]";
}

/**
 *  A toroid images a point stigmatically when its two radii satisfy the Coddington equations for the same distances:
 *  meridionally 1/p + 1/q = 2 / (R sin theta), sagittally 1/p + 1/q = 2 sin(theta) / rho. For 1:1 imaging (p = q):
 *  R = p / sin theta (longRadius, meridional) and rho = p sin theta (shortRadius, sagittal), concave.
 *
 *  First order: the image coordinate at q does not depend on the emission angle, so the least squares slopes du/dphi and
 *  du/dpsi vanish there; without focusing they would be p + q = 2000 mm/rad. They must be below 1e-3 (p + q), which
 *  places both foci within 0.1 % of q. An exact trace of the torus gives 0.03 and 0.1 mm/rad.
 *
 *  Third order: at p = q the coma cancels by symmetry and the residual aberrations are cubic in the angles; an exact
 *  trace of the torus with +-0.5 mrad of divergence gives rms spots of 1.4e-5 mm (sagittal) and 3.1e-5 mm (meridional),
 *  against 0.58 mm without focusing. Both must be below 1e-4 mm.
 */
TEST_P(Analytic_Focusing, ToroidImagesPointToPoint) {
    const double p = 1000, theta = 0.05, sigma = 5e-4;

    auto source = pointSource(2000);
    // element by element: GCC 16 crashes (ICE in build_vec_init) on a braced list that uses a local constant
    source.rayAngle[0] = UniformDistribution{0.0, 2 * sigma};
    source.rayAngle[1] = UniformDistribution{0.0, 2 * sigma};

    const ToroidCurvature toroid{.longRadius = p / std::sin(theta), .shortRadius = p * std::sin(theta), .toroidType = ToroidType::Concave};
    const glm::dvec3 mirrorPos(0, 0, p);
    const auto mirror = goldMirror(mirrorAt(mirrorPos, theta), toroid, RectArea{40, 40});
    const auto screen = detector(screenAt(mirrorPos + p * beamDirection(2 * theta), 2 * theta));

    const auto rays = trace(Beamline{{source, mirror, screen}}, GetParam());
    const auto spot = spotAt(rays, 2);
    ASSERT_GT(spot.x.size(), 1900u);

    std::vector<double> phi, psi;
    for (const int e : spot.emission) {
        phi.push_back(phiOf(direction(rays, e)));
        psi.push_back(psiOf(direction(rays, e)));
    }
    EXPECT_LT(std::abs(fitSlope(phi, spot.x)), 1e-3 * 2 * p) << "sagittal focus [mm/rad]";
    EXPECT_LT(std::abs(fitSlope(psi, spot.z)), 1e-3 * 2 * p) << "meridional focus [mm/rad]";
    EXPECT_LT(rms(spot.x), 1e-4) << "sagittal spot [mm]";
    EXPECT_LT(rms(spot.z), 1e-4) << "meridional spot [mm]";
}

INSTANTIATE_TEST_SUITE_P(, Analytic_Focusing, testing::ValuesIn(backends()), backendName);
