#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "rayx/Tracer/Kernel/Complex.h"
#include "support/Backends.h"
#include "support/DeviceRun.h"

using namespace rayx::test;
using rayx::detail::complex::Complex;
using StdComplex = std::complex<double>;

namespace {

/**
 *  Arguments: generic points in every quadrant, points on the real axis with a signed zero imaginary part (on and
 *  off the branch cuts), and the region the Fresnel code lives in -- refractive indices just below 1 with tiny
 *  absorption, Snell arguments around and just above 1. No |z| near 1e150 or 1e-150 and no +-i, which Complex.h
 *  documents as out of scope.
 */
constexpr int N_ARGS = 22;
constexpr double ARGS[N_ARGS][2] = {
    {0.5, 0.3},     {-1.2, 0.7},       {-0.3, -2.2},     {3.5, 1.0},           {10.0, -5.0},       {1e-3, 2e-3},
    {0.0, 1.5},     {-0.7, 0.0},       {2.0, 0.0},       {2.0, -0.0},          {-4.0, 0.0},        {-4.0, -0.0},
    {0.0, 2.0},     {-0.0, 2.0},       {0.999, 1e-7},    {1.0000001, 1e-9},    {1.02, -0.003},     {0.9999998, 2.3e-8},
    {1.0, 0.0},     {0.0, -0.4},       {-2.5, -1e-12},   {7.0, 3.0},
};

/** every function of Complex.h at one argument; plain doubles so that it copies back from any device */
struct Results {
    double sqrt[2], exp[2], log[2], sin[2], cos[2], asin[2], acos[2], atan[2], polar[2];
    double abs, arg;
};

struct EvalAll {
    double re[N_ARGS], im[N_ARGS];

    ALPAKA_FN_ACC Results operator()(const int i) const {
        namespace c = rayx::detail::complex;
        const Complex z{re[i], im[i]};
        Results r;
        const auto put = [](double* out, const Complex w) {
            out[0] = w.real();
            out[1] = w.imag();
        };
        put(r.sqrt, c::sqrt(z));
        put(r.exp, c::exp(z));
        put(r.log, c::log(z));
        put(r.sin, c::sin(z));
        put(r.cos, c::cos(z));
        put(r.asin, c::asin(z));
        put(r.acos, c::acos(z));
        put(r.atan, c::atan(z));
        // polar takes a modulus and an angle; reuse the argument as (|re|, im)
        put(r.polar, c::polar(re[i] < 0 ? -re[i] : re[i], im[i]));
        r.abs = c::abs(z);
        r.arg = c::arg(z);
        return r;
    }
};

EvalAll makeEvalAll() {
    EvalAll e;
    for (int i = 0; i < N_ARGS; ++i) {
        e.re[i] = ARGS[i][0];
        e.im[i] = ARGS[i][1];
    }
    return e;
}

/**
 *  the tolerance: std::complex is accurate to an ulp or so; Complex.h documents its device bodies as agreeing to
 *  ~1e-16 in the range used. 1e-14 of max(1, |expected|) is ~50 ulp, generous for rounding and still far below any
 *  real error such as a wrong branch (O(1)) or a lost imaginary part.
 */
void expectClose(const double* got, const StdComplex want, const char* fn, const StdComplex z) {
    const double tol = 1e-14 * std::max(1.0, std::abs(want));
    EXPECT_NEAR(got[0], want.real(), tol) << fn << z << " real part";
    EXPECT_NEAR(got[1], want.imag(), tol) << fn << z << " imaginary part";
}

}  // namespace

class Component_ComplexOnDevice : public testing::TestWithParam<rayx::DeviceType> {};

/** Every elementary function of the kernel's complex type, evaluated in a kernel, against std::complex<double>. */
TEST_P(Component_ComplexOnDevice, MatchesStdComplex) {
    const auto res = runOnDevice<Results>(GetParam(), makeEvalAll(), N_ARGS);
    for (int i = 0; i < N_ARGS; ++i) {
        const StdComplex z{ARGS[i][0], ARGS[i][1]};
        const auto& r = res[i];
        expectClose(r.sqrt, std::sqrt(z), "sqrt", z);
        expectClose(r.exp, std::exp(z), "exp", z);
        expectClose(r.log, std::log(z), "log", z);
        expectClose(r.sin, std::sin(z), "sin", z);
        expectClose(r.cos, std::cos(z), "cos", z);
        expectClose(r.asin, std::asin(z), "asin", z);
        expectClose(r.acos, std::acos(z), "acos", z);
        expectClose(r.atan, std::atan(z), "atan", z);
        expectClose(r.polar, std::polar(std::abs(z.real()), z.imag()), "polar", z);
        EXPECT_NEAR(r.abs, std::abs(z), 1e-15 * std::max(1.0, std::abs(z))) << "abs" << z;
        EXPECT_NEAR(r.arg, std::arg(z), 1e-15 * std::numbers::pi) << "arg" << z;
    }
}

/**
 *  asin of a real argument above 1 lies on the branch cut, and the sign of the zero imaginary part picks the side
 *  (C99 Annex G, which std::complex follows): asin(2 + 0i) = pi/2 + 1.3169578969248166 i, asin(2 - 0i) its
 *  conjugate, 1.3169578969248166 = acosh(2). This is exactly the Snell argument of total external reflection, where
 *  the transmitted wave's direction of decay depends on this sign. acos, sqrt, log and atan must be consistent.
 */
TEST_P(Component_ComplexOnDevice, BranchCutsFollowSignedZero) {
    const auto res = runOnDevice<Results>(GetParam(), makeEvalAll(), N_ARGS);
    const double ach = 1.3169578969248166, pi = std::numbers::pi;
    const auto at = [&](const double re, const double im) -> const Results& {
        for (int i = 0; i < N_ARGS; ++i)
            if (ARGS[i][0] == re && ARGS[i][1] == im && std::signbit(ARGS[i][1]) == std::signbit(im) &&
                std::signbit(ARGS[i][0]) == std::signbit(re))
                return res[i];
        throw std::logic_error("argument not in ARGS");
    };
    const double tol = 1e-15 * 4;

    const auto& p = at(2.0, 0.0);
    EXPECT_NEAR(p.asin[0], pi / 2, tol);
    EXPECT_NEAR(p.asin[1], +ach, tol) << "asin(2 + 0i)";
    EXPECT_NEAR(p.acos[0], 0.0, tol);
    EXPECT_NEAR(p.acos[1], -ach, tol) << "acos(2 + 0i)";

    const auto& m = at(2.0, -0.0);
    EXPECT_NEAR(m.asin[0], pi / 2, tol);
    EXPECT_NEAR(m.asin[1], -ach, tol) << "asin(2 - 0i)";
    EXPECT_NEAR(m.acos[0], 0.0, tol);
    EXPECT_NEAR(m.acos[1], +ach, tol) << "acos(2 - 0i)";

    const auto& np = at(-4.0, 0.0);
    EXPECT_NEAR(np.sqrt[1], +2.0, tol) << "sqrt(-4 + 0i) = +2i";
    EXPECT_NEAR(np.log[1], +pi, tol) << "log(-4 + 0i) = ln 4 + i pi";
    EXPECT_NEAR(np.arg, +pi, tol);

    const auto& nm = at(-4.0, -0.0);
    EXPECT_NEAR(nm.sqrt[1], -2.0, tol) << "sqrt(-4 - 0i) = -2i";
    EXPECT_NEAR(nm.log[1], -pi, tol) << "log(-4 - 0i) = ln 4 - i pi";
    EXPECT_NEAR(nm.arg, -pi, tol);

    // atan(+-0 + 2i) = +-pi/2 + i ln(3)/2: the cuts run along the imaginary axis beyond +-i, the zero real part picks the side
    EXPECT_NEAR(at(0.0, 2.0).atan[0], +pi / 2, tol) << "atan(+0 + 2i)";
    EXPECT_NEAR(at(-0.0, 2.0).atan[0], -pi / 2, tol) << "atan(-0 + 2i)";
    EXPECT_NEAR(at(0.0, 2.0).atan[1], std::log(3.0) / 2, tol);
}

INSTANTIATE_TEST_SUITE_P(, Component_ComplexOnDevice, testing::ValuesIn(backends()), backendName);
