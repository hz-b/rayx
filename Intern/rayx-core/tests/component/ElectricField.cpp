#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

#include "rayx/Tracer/Kernel/ElectricField.h"
#include "support/Backends.h"
#include "support/DeviceRun.h"

using namespace rayx::test;
using rayx::detail::complex::Complex;
using C = std::complex<double>;

namespace {

namespace k = rayx::detail::kernel;

// ---- local to global ----

/** a local field and an orthonormal (forward, up) frame, given by angles so that forward and up are exactly unit */
struct FrameCase {
    double ex[2], ey[2];      ///< local field: horizontal, vertical; real and imaginary parts
    double theta, phi, roll;  ///< forward = spherical(theta, phi); up rotated about forward by roll
};

constexpr int N_FRAMES                 = 6;
constexpr FrameCase FRAMES[N_FRAMES] = {
    // along +z with up = +y (at theta = 0 the unrolled up is -x, d/dphi is +y, so a roll of pi/2 gives +y)
    {{1, 0}, {0, 0}, 0, 0, 1.5707963267948966},  // horizontal
    {{0, 0}, {1, 0}, 0, 0, 1.5707963267948966},  // vertical
    {{0.6, 0.2}, {-0.3, 0.7}, 0.4, 1.1, 0.3}, // elliptical, oblique
    {{0.0, 1.0}, {1.0, 0.0}, 1.2, -2.0, -1.0},
    {{2.5, -1.0}, {0.1, 0.4}, 2.9, 0.5, 2.0}, // nearly backwards
    {{1e-3, 0}, {0, 3e-3}, 1.5707963267948966, 0.0, 0.0},
};

struct Frame {
    double forward[3], up[3];
};

/** forward = (sin t cos p, sin t sin p, cos t); up = the unit tangent along -theta, then rolled about forward */
Frame makeFrame(const FrameCase& c) {
    const double st = std::sin(c.theta), ct = std::cos(c.theta), sp = std::sin(c.phi), cp = std::cos(c.phi);
    const double f[3] = {st * cp, st * sp, ct};
    const double u0[3] = {-ct * cp, -ct * sp, st};  // d/dtheta, negated: points "up" for theta < pi/2
    const double r0[3] = {-sp, cp, 0};              // d/dphi, unit, perpendicular to both
    Frame fr;
    for (int j = 0; j < 3; ++j) {
        fr.forward[j] = f[j];
        fr.up[j]      = std::cos(c.roll) * u0[j] + std::sin(c.roll) * r0[j];
    }
    return fr;
}

struct GlobalResult {
    double viaVectors[3][2];  ///< localToGlobalElectricField(local, forward, up)
    double viaMatrix[3][2];   ///< localToGlobalElectricField(local, rotationMatrix(forward, up))
    double matrixForward[3];  ///< rotationMatrix(forward, up) * (0, 0, 1)
    double localIntensity, globalIntensity;
};

struct ToGlobal {
    FrameCase cases[N_FRAMES];
    Frame frames[N_FRAMES];

    ALPAKA_FN_ACC GlobalResult operator()(const int i) const {
        const auto& c = cases[i];
        const auto& f = frames[i];
        const k::LocalElectricField local(Complex{c.ex[0], c.ex[1]}, Complex{c.ey[0], c.ey[1]});
        const glm::dvec3 forward(f.forward[0], f.forward[1], f.forward[2]), up(f.up[0], f.up[1], f.up[2]);
        const auto rot = k::rotationMatrix(forward, up);
        const auto a   = k::localToGlobalElectricField(local, forward, up);
        const auto b   = k::localToGlobalElectricField(local, rot);
        const auto z   = rot * glm::dvec3(0, 0, 1);
        GlobalResult r;
        for (int j = 0; j < 3; ++j) {
            r.viaVectors[j][0] = a[j].real();
            r.viaVectors[j][1] = a[j].imag();
            r.viaMatrix[j][0]  = b[j].real();
            r.viaMatrix[j][1]  = b[j].imag();
            r.matrixForward[j] = z[j];
        }
        r.localIntensity  = k::intensity(local);
        r.globalIntensity = k::intensity(a);
        return r;
    }
};

ToGlobal makeToGlobal() {
    ToGlobal t;
    for (int i = 0; i < N_FRAMES; ++i) {
        t.cases[i]  = FRAMES[i];
        t.frames[i] = makeFrame(FRAMES[i]);
    }
    return t;
}

double norm2(const C a, const C b) { return std::norm(a) + std::norm(b); }

// ---- stokes ----

constexpr int N_STOKES                    = 9;
constexpr double STOKES[N_STOKES][4] = {
    {1, 1, 0, 0},     // horizontal
    {1, -1, 0, 0},    // vertical
    {2, 0, 2, 0},     // +45 deg
    {2, 0, -2, 0},    // -45 deg
    {1, 0, 0, 1},     // circular
    {1, 0, 0, -1},    // circular, other hand
    {3, 1, 2, 2},     // elliptical, fully polarized: 1 + 4 + 4 = 9
    {5, -3, 0, 4},    // elliptical, fully polarized: 9 + 16 = 25
    {0.5, 0.3, 0, 0.4},
};

struct LocalResult {
    double ex[2], ey[2];
};

struct FromStokes {
    double s[N_STOKES][4];
    double partial[4];  ///< evaluated at index N_STOKES

    ALPAKA_FN_ACC LocalResult operator()(const int i) const {
        const double* v = i < N_STOKES ? s[i] : partial;
        const auto f    = k::stokesToLocalElectricField(k::Stokes(v[0], v[1], v[2], v[3]));
        return LocalResult{{f.x.real(), f.x.imag()}, {f.y.real(), f.y.imag()}};
    }
};

/** a partially polarized input: degree of polarization sqrt(0.36 + 0.04 + 0.09) = 0.7 */
constexpr double PARTIAL[4] = {1, 0.6, 0.2, 0.3};

FromStokes makeFromStokes() {
    FromStokes f;
    for (int i = 0; i < N_STOKES; ++i)
        for (int j = 0; j < 4; ++j) f.s[i][j] = STOKES[i][j];
    for (int j = 0; j < 4; ++j) f.partial[j] = PARTIAL[j];
    return f;
}

/**
 *  Stokes parameters of a coherent field (Ex, Ey), Ex horizontal, Ey vertical (Born & Wolf, Hecht):
 *  I = |Ex|^2 + |Ey|^2, Q = |Ex|^2 - |Ey|^2, U = 2 Re(conj(Ex) Ey), V = 2 Im(conj(Ex) Ey).
 *  The sign of V is a convention; the one here is the common optics one for phasors E exp(-i omega t). It is checked
 *  by a separate test, so that a convention difference shows up on its own.
 */
std::array<double, 4> stokesOf(const LocalResult& r) {
    const C ex{r.ex[0], r.ex[1]}, ey{r.ey[0], r.ey[1]};
    const C x = std::conj(ex) * ey;
    return {std::norm(ex) + std::norm(ey), std::norm(ex) - std::norm(ey), 2 * x.real(), 2 * x.imag()};
}

}  // namespace

class Component_ElectricFieldOnDevice : public testing::TestWithParam<rayx::DeviceType> {};

/**
 *  Intensity is the squared norm of the field, |Ex|^2 + |Ey|^2 (+ |Ez|^2), computed here with std::complex. A
 *  rotation is unitary, so the global field carries the local intensity; a transverse wave has E . forward = 0
 *  (both real and imaginary parts) once rotated into the frame whose forward axis is the ray direction.
 */
TEST_P(Component_ElectricFieldOnDevice, LocalToGlobalIsARotationIntoTheTransversePlane) {
    const auto res = runOnDevice<GlobalResult>(GetParam(), makeToGlobal(), N_FRAMES);
    for (int i = 0; i < N_FRAMES; ++i) {
        const auto& c  = FRAMES[i];
        const auto fr  = makeFrame(c);
        const auto& r  = res[i];
        const double I = norm2(C{c.ex[0], c.ex[1]}, C{c.ey[0], c.ey[1]});
        const double tol = 1e-14 * std::max(1.0, I);

        EXPECT_NEAR(r.localIntensity, I, tol) << "case " << i;
        double globalI = 0;
        C dotForward   = 0;
        for (int j = 0; j < 3; ++j) {
            const C e{r.viaVectors[j][0], r.viaVectors[j][1]};
            globalI += std::norm(e);
            dotForward += e * fr.forward[j];
        }
        EXPECT_NEAR(globalI, I, tol) << "case " << i << ": a rotation preserves the intensity";
        EXPECT_NEAR(r.globalIntensity, I, tol) << "case " << i;
        EXPECT_NEAR(std::abs(dotForward), 0.0, 1e-14 * std::sqrt(std::max(1.0, I))) << "case " << i << ": field not transverse";
    }
}

/**
 *  The overload taking a rotation matrix agrees with the one taking (forward, up) when given rotationMatrix(forward,
 *  up); and that matrix maps the local +z axis, the direction a ray travels in its own frame (README conventions), to
 *  forward. Assumption: rotationMatrix(forward, up) is the matrix of the ray frame, i.e. its third column is forward.
 */
TEST_P(Component_ElectricFieldOnDevice, MatrixOverloadMatchesVectorOverload) {
    const auto res = runOnDevice<GlobalResult>(GetParam(), makeToGlobal(), N_FRAMES);
    for (int i = 0; i < N_FRAMES; ++i) {
        const auto fr = makeFrame(FRAMES[i]);
        const auto& r = res[i];
        for (int j = 0; j < 3; ++j) {
            EXPECT_NEAR(r.viaMatrix[j][0], r.viaVectors[j][0], 1e-14) << "case " << i << " component " << j;
            EXPECT_NEAR(r.viaMatrix[j][1], r.viaVectors[j][1], 1e-14) << "case " << i << " component " << j;
            EXPECT_NEAR(r.matrixForward[j], fr.forward[j], 1e-14) << "case " << i << " component " << j;
        }
    }
}

/**
 *  With forward = +z and up = +y, the local frame is the global one: the horizontal component (README: the direction
 *  phi grows in, +x at phi = 0) lands on the x axis, the vertical one on the y axis. Only the axis is checked, not its
 *  sign, because the README does not fix whether "vertical" is +y or the direction psi grows in (-y). The images of
 *  the two unit fields span a right-handed frame with forward, as they must under a proper rotation.
 */
TEST_P(Component_ElectricFieldOnDevice, ComponentsLandOnTheirAxes) {
    const auto res = runOnDevice<GlobalResult>(GetParam(), makeToGlobal(), 2);
    // case 0: purely horizontal; case 1: purely vertical. the roll of pi/2 leaves up off +y by ~6e-17
    const double tol = 1e-15;
    EXPECT_NEAR(std::abs(res[0].viaVectors[0][0]), 1.0, tol);
    EXPECT_NEAR(res[0].viaVectors[1][0], 0.0, tol);
    EXPECT_NEAR(res[0].viaVectors[2][0], 0.0, tol);
    EXPECT_NEAR(res[1].viaVectors[0][0], 0.0, tol);
    EXPECT_NEAR(std::abs(res[1].viaVectors[1][0]), 1.0, tol);
    EXPECT_NEAR(res[1].viaVectors[2][0], 0.0, tol);
    const auto& h = res[0].viaVectors;
    const auto& v = res[1].viaVectors;
    EXPECT_NEAR(h[0][0] * v[1][0] - h[1][0] * v[0][0], 1.0, tol) << "horizontal x vertical must be forward (+z)";
}

/**
 *  A fully polarized Stokes vector (I^2 = Q^2 + U^2 + V^2) describes one coherent field exactly, so the field's own
 *  Stokes parameters, computed with the textbook definitions above, give I, Q and U back. V is checked separately.
 */
TEST_P(Component_ElectricFieldOnDevice, StokesRoundTripFullyPolarized) {
    const auto res = runOnDevice<LocalResult>(GetParam(), makeFromStokes(), N_STOKES);
    for (int i = 0; i < N_STOKES; ++i) {
        const auto s   = stokesOf(res[i]);
        const double I = STOKES[i][0], tol = 1e-14 * std::max(1.0, I);
        EXPECT_NEAR(s[0], I, tol) << "case " << i << ": intensity";
        EXPECT_NEAR(s[1], STOKES[i][1], tol) << "case " << i << ": Q";
        EXPECT_NEAR(s[2], STOKES[i][2], tol) << "case " << i << ": U";
        EXPECT_NEAR(std::abs(s[3]), std::abs(STOKES[i][3]), tol) << "case " << i << ": |V|";
    }
}

/**
 *  The handedness: V = 2 Im(conj(Ex) Ey) with the textbook definition. Assumption: rayx uses this sign convention
 *  (the IAU / Born & Wolf one for fields written as E exp(-i omega t)); a failure here alone means the opposite
 *  convention, not a broken field, and should be settled by documenting it.
 */
TEST_P(Component_ElectricFieldOnDevice, StokesCircularHandedness) {
    const auto res = runOnDevice<LocalResult>(GetParam(), makeFromStokes(), N_STOKES);
    for (int i = 0; i < N_STOKES; ++i) {
        const double tol = 1e-14 * std::max(1.0, STOKES[i][0]);
        EXPECT_NEAR(stokesOf(res[i])[3], STOKES[i][3], tol) << "case " << i << ": V";
    }
}

/**
 *  Partially polarized light, as documented: I and Q are kept, and U and V are scaled up together until the field is
 *  fully polarized, i.e. U^2 + V^2 = I^2 - Q^2 with U : V unchanged.
 */
TEST_P(Component_ElectricFieldOnDevice, StokesPartialPolarizationKeepsIAndQ) {
    const auto res = runOnDevice<LocalResult>(GetParam(), makeFromStokes(), N_STOKES + 1);
    const auto s   = stokesOf(res[N_STOKES]);
    const double I = PARTIAL[0], Q = PARTIAL[1], U = PARTIAL[2], V = PARTIAL[3];
    const double scale = std::sqrt((I * I - Q * Q) / (U * U + V * V));
    EXPECT_NEAR(s[0], I, 1e-14);
    EXPECT_NEAR(s[1], Q, 1e-14);
    EXPECT_NEAR(s[2], scale * U, 1e-14);
    EXPECT_NEAR(std::abs(s[3]), scale * std::abs(V), 1e-14);
}

INSTANTIATE_TEST_SUITE_P(, Component_ElectricFieldOnDevice, testing::ValuesIn(backends()), backendName);
