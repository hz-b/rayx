/**
 *  @file
 *  @brief Complex numbers for the kernel.
 *
 *  The type cannot be switched on the backend: `ALPAKA_FN_ACC` becomes `__device__ __host__`
 *  whenever *nvcc compiles the translation unit*, not when the CUDA backend is selected, and one
 *  nvcc TU instantiates the tracer for both the OpenMP and the CUDA backend. So the type has to be
 *  device safe in every build, for every backend. We use `alpaka::Complex`, which is host-device
 *  throughout and layout compatible with `std::complex`.
 *
 *  Only the *implementation* of the math varies, and it varies per compilation pass:
 *
 *  - host pass: alpaka's own free functions, which convert to `std::complex`, call the standard
 *    library and convert back. The CPU path is therefore bit-identical to std::complex, and it
 *    stays that way whether or not CUDA is enabled, because the host pass takes this branch in
 *    both builds.
 *  - device pass: our own bodies, because alpaka's device math is only reachable as
 *    `alpaka::math::foo(acc, z)` and the kernel deliberately does not carry an accelerator.
 *
 *  Both branches must export the same set of names, or code would build for the CPU and fail for
 *  the GPU. Keep the two lists in step when adding a function.
 *
 *  See other/complex-and-variant.md for why this type and not `cuda::std::complex`.
 */

#pragma once

#include <alpaka/core/Common.hpp>
#include <alpaka/core/Config.hpp>
#include <alpaka/math/Complex.hpp>
#include <cmath>
#include <complex>
#include <glm/glm.hpp>
#include <type_traits>

#include "rayx/detail/Tracer/Kernel/Constants.h"

namespace rayx::detail {

namespace complex {

/**
 *  The kernel's complex type.
 *
 *  Templated as `tcomplex` so the glm operator overloads below can be parameterised on the scalar. Note alpaka renames this to
 * `alpaka::math::Complex` in 3.0.
 */
template <typename T>
using tcomplex = alpaka::Complex<T>;

using Complex = tcomplex<double>;

}  // namespace complex

using cvec2 = glm::tvec2<complex::Complex>;
using cvec3 = glm::tvec3<complex::Complex>;
using cmat3 = glm::tmat3x3<complex::Complex>;

// GLM_FORCE_XYZW_ONLY (Intern/rayx-lib/CMakeLists.txt) is what makes these default constructible:
// glm's swizzle unions would otherwise hold a scalar with a non-trivial constructor.
static_assert(std::is_default_constructible_v<cvec2>);
static_assert(std::is_default_constructible_v<cvec3>);
static_assert(std::is_default_constructible_v<cmat3>);

// the public Rays and the material tables hold std::complex<double>, and we memcpy between them
static_assert(sizeof(complex::Complex) == sizeof(std::complex<double>));
static_assert(alignof(complex::Complex) == alignof(std::complex<double>));
static_assert(std::is_trivially_copyable_v<complex::Complex>);
static_assert(std::is_standard_layout_v<complex::Complex>);

namespace complex {

// Real-argument overloads. Crystal.h calls complex::sqrt, complex::acos and complex::sin on plain
// doubles and expects to find the <cmath> overloads in this namespace. nvcc makes these callable from device code for arithmetic types.
using std::acos;
using std::asin;
using std::atan;
using std::cos;
using std::exp;
using std::log;
using std::sin;
using std::sqrt;

// TODO: ALPAKA_ARCH_PTX is defined from __CUDA_ARCH__, so a HIP device pass would fall into the
// host branch and fail. Widen this when a HIP backend appears.
#if ALPAKA_ARCH_PTX

//////////////////////////////////////////////////////////////
// device pass -- what alpaka cannot give us without an accelerator
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline double abs(const Complex z) { return ::hypot(z.real(), z.imag()); }

ALPAKA_FN_ACC inline double arg(const Complex z) { return ::atan2(z.imag(), z.real()); }

ALPAKA_FN_ACC inline Complex conj(const Complex z) { return Complex{z.real(), -z.imag()}; }

ALPAKA_FN_ACC inline Complex polar(const double r, const double theta = 0.0) {
    double s, c;
    ::sincos(theta, &s, &c);
    return Complex{r * c, r * s};
}

ALPAKA_FN_ACC inline Complex exp(const Complex z) {
    double s, c;
    ::sincos(z.imag(), &s, &c);
    const auto e = ::exp(z.real());
    return Complex{e * c, e * s};
}

ALPAKA_FN_ACC inline Complex log(const Complex z) { return Complex{::log(abs(z)), arg(z)}; }

/// principal square root, branch cut along the negative real axis. written to avoid squaring.
ALPAKA_FN_ACC inline Complex sqrt(const Complex z) {
    const auto re = z.real();
    const auto im = z.imag();

    if (re == 0.0 && im == 0.0) return Complex{0.0, im};  // keeps the sign of zero, as csqrt does

    const auto t = ::sqrt((::fabs(re) + ::hypot(re, im)) * 0.5);
    if (re >= 0.0) return Complex{t, im / (2.0 * t)};
    return Complex{::fabs(im) / (2.0 * t), ::copysign(t, im)};
}

// addition formulas, not 0.5 * (exp(iz) +- exp(-iz)) -- the exponential form cancels and is what
// makes alpaka's device trig inaccurate.
ALPAKA_FN_ACC inline Complex sin(const Complex z) {
    double s, c;
    ::sincos(z.real(), &s, &c);
    return Complex{s * ::cosh(z.imag()), c * ::sinh(z.imag())};
}

ALPAKA_FN_ACC inline Complex cos(const Complex z) {
    double s, c;
    ::sincos(z.real(), &s, &c);
    return Complex{c * ::cosh(z.imag()), -s * ::sinh(z.imag())};
}

/**
 *  asin and acos use the logarithmic identities, atan computes its real and imaginary parts directly.
 *  The host pass does neither -- it goes through the standard library -- so the GPU is the less
 *  accurate of the two here.
 *
 *  tests/component/Complex.cpp checks them against std::complex to 1e-14 * max(1, |result|), at
 *  selected points including the range the Fresnel code actually uses: refractive indices near 1 with
 *  small imaginary parts, and Snell arguments around and just above 1 (the total-reflection branch).
 *  Two regimes of asin and acos do NOT agree, both unreachable from the physics:
 *
 *  - |z| above ~1e150: the product under the square root overflows, so the result is NaN. std
 *    rescales. A refractive index or Snell argument never gets near this.
 *  - |z| below ~1e-150: `(1.0 - z) * (1.0 + z)` rounds to exactly 1 and the imaginary part is lost
 *    inside `log`, so asin(z) comes back real instead of ~z. Needs a log1p formulation. Grazing
 *    incidence in this code means milliradians, not 1e-300.
 *
 *  TODO: if a GPU/CPU comparison ever disagrees beyond tolerance, port the Hull/Tang/Thompson
 *  algorithm from FreeBSD msun (BSD-2-Clause) rather than patching the identities.
 */
ALPAKA_FN_ACC inline Complex asin(const Complex z) {
    const auto i = Complex{0.0, 1.0};
    // factored, because `1.0 - z * z` loses precision to cancellation near z = +-1.
    // `1.0 - z`, not `Complex{1.0, 0.0} - z`: the branch of sqrt is selected by the SIGN OF
    // ZERO of the imaginary part, and real-minus-complex negates it (`{lhs - re, -im}`) while
    // complex-minus-complex computes `0.0 - 0.0` = +0. Getting this wrong conjugates the result for
    // real arguments above 1 -- which is exactly the total-reflection branch of Snell's law.
    return -i * log(i * z + sqrt((1.0 - z) * (1.0 + z)));
}

ALPAKA_FN_ACC inline Complex acos(const Complex z) { return Complex{0.5 * PI, 0.0} - asin(z); }

ALPAKA_FN_ACC inline Complex atan(const Complex z) {
    const auto x = z.real();
    const auto y = z.imag();
    // the sign of a zero real part picks the side of the branch cut: atan2 keeps it, a complex division does not
    return Complex{0.5 * ::atan2(2.0 * x, (1.0 - x) * (1.0 + x) - y * y), 0.25 * ::log1p(4.0 * y / (x * x + (y - 1.0) * (y - 1.0)))};
}

#else

//////////////////////////////////////////////////////////////
// host pass -- alpaka's own, which forward to std::complex
//////////////////////////////////////////////////////////////

// alpaka exports only the Complex type (alpaka/math/Complex.hpp re-exports `internal::Complex` and
// nothing else), so its free functions have to be named through `internal`. ADL would reach most of
// them, but not polar, whose arguments are real -- and call sites write `complex::abs(z)`
// qualified, which does not use ADL at all. Hence the explicit list.
using alpaka::internal::abs;
using alpaka::internal::acos;
using alpaka::internal::arg;
using alpaka::internal::asin;
using alpaka::internal::atan;
using alpaka::internal::conj;
using alpaka::internal::cos;
using alpaka::internal::exp;
using alpaka::internal::log;
using alpaka::internal::polar;
using alpaka::internal::sin;
using alpaka::internal::sqrt;

#endif

/// alpaka provides neither `real` nor `imag` as free functions, so these are ours on both passes.
ALPAKA_FN_HOST_ACC inline double real(const Complex z) { return z.real(); }
ALPAKA_FN_HOST_ACC inline double imag(const Complex z) { return z.imag(); }

//////////////////////////////////////////////////////////////
// componentwise helpers over glm vectors of complex
//////////////////////////////////////////////////////////////

ALPAKA_FN_ACC inline glm::dvec2 abs(const cvec2 v) { return glm::dvec2(abs(v.x), abs(v.y)); }

ALPAKA_FN_ACC inline glm::dvec3 abs(const cvec3 v) { return glm::dvec3(abs(v.x), abs(v.y), abs(v.z)); }

ALPAKA_FN_ACC inline glm::dvec2 arg(const cvec2 v) { return glm::dvec2(arg(v.x), arg(v.y)); }

ALPAKA_FN_ACC inline glm::dvec3 arg(const cvec3 v) { return glm::dvec3(arg(v.x), arg(v.y), arg(v.z)); }

ALPAKA_FN_ACC inline cvec2 polar(const glm::dvec2 mag, const glm::dvec2 theta) { return cvec2(polar(mag.x, theta.x), polar(mag.y, theta.y)); }

ALPAKA_FN_ACC inline cvec3 polar(const glm::dvec3 mag, const glm::dvec3 theta) {
    return cvec3(polar(mag.x, theta.x), polar(mag.y, theta.y), polar(mag.z, theta.z));
}

}  // namespace complex

}  // namespace rayx::detail

/**
 *  glm refuses mixed scalar types, so every real-times-complex combination the kernel uses needs
 *  its own overload. The matrix-times-vector overloads take a deduced `vec<3, tcomplex<T>, Q>`, not
 *  `mat<3, 3, tcomplex<T>, Q>::row_type`: the nested form is a non-deduced context, so considering
 *  the overload substitutes T = Complex<double> and instantiates `Complex<Complex<double>>`, which
 *  trips alpaka's `static_assert(std::is_floating_point_v<T>)` -- a hard error, not SFINAE.
 */
namespace glm {

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v,
                                                                                         T scalar) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(v.x * scalar, v.y * scalar, v.z * scalar);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(vec<3, T, Q> const& v,
                                                                                         rayx::detail::complex::tcomplex<T> scalar) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(v.x * scalar, v.y * scalar, v.z * scalar);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v,
                                                                                         rayx::detail::complex::tcomplex<T> scalar) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(v.x * scalar, v.y * scalar, v.z * scalar);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(T scalar,
                                                                                         vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(scalar * v.x, scalar * v.y, scalar * v.z);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(rayx::detail::complex::tcomplex<T> scalar,
                                                                                         vec<3, T, Q> const& v) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(scalar * v.x, scalar * v.y, scalar * v.z);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(rayx::detail::complex::tcomplex<T> scalar,
                                                                                         vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(scalar * v.x, scalar * v.y, scalar * v.z);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(mat<3, 3, T, Q> const& m,
                                                                                         vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z, m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z,
                                                         m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR vec<3, rayx::detail::complex::tcomplex<T>, Q> operator*(vec<3, rayx::detail::complex::tcomplex<T>, Q> const& v,
                                                                                         mat<3, 3, T, Q> const& m) {
    return vec<3, rayx::detail::complex::tcomplex<T>, Q>(m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                                                         m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z);
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> operator*(
    mat<3, 3, T, Q> const& m1, mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> const& m2) {
    using C = rayx::detail::complex::tcomplex<T>;

    T const a00 = m1[0][0], a01 = m1[0][1], a02 = m1[0][2];
    T const a10 = m1[1][0], a11 = m1[1][1], a12 = m1[1][2];
    T const a20 = m1[2][0], a21 = m1[2][1], a22 = m1[2][2];

    C const b00 = m2[0][0], b01 = m2[0][1], b02 = m2[0][2];
    C const b10 = m2[1][0], b11 = m2[1][1], b12 = m2[1][2];
    C const b20 = m2[2][0], b21 = m2[2][1], b22 = m2[2][2];

    return mat<3, 3, C, Q>{
        a00 * b00 + a10 * b01 + a20 * b02, a01 * b00 + a11 * b01 + a21 * b02, a02 * b00 + a12 * b01 + a22 * b02,
        a00 * b10 + a10 * b11 + a20 * b12, a01 * b10 + a11 * b11 + a21 * b12, a02 * b10 + a12 * b11 + a22 * b12,
        a00 * b20 + a10 * b21 + a20 * b22, a01 * b20 + a11 * b21 + a21 * b22, a02 * b20 + a12 * b21 + a22 * b22,
    };
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> operator*(
    mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> const& m1, mat<3, 3, T, Q> const& m2) {
    using C = rayx::detail::complex::tcomplex<T>;

    C const a00 = m1[0][0], a01 = m1[0][1], a02 = m1[0][2];
    C const a10 = m1[1][0], a11 = m1[1][1], a12 = m1[1][2];
    C const a20 = m1[2][0], a21 = m1[2][1], a22 = m1[2][2];

    T const b00 = m2[0][0], b01 = m2[0][1], b02 = m2[0][2];
    T const b10 = m2[1][0], b11 = m2[1][1], b12 = m2[1][2];
    T const b20 = m2[2][0], b21 = m2[2][1], b22 = m2[2][2];

    return mat<3, 3, C, Q>{
        a00 * b00 + a10 * b01 + a20 * b02, a01 * b00 + a11 * b01 + a21 * b02, a02 * b00 + a12 * b01 + a22 * b02,
        a00 * b10 + a10 * b11 + a20 * b12, a01 * b10 + a11 * b11 + a21 * b12, a02 * b10 + a12 * b11 + a22 * b12,
        a00 * b20 + a10 * b21 + a20 * b22, a01 * b20 + a11 * b21 + a21 * b22, a02 * b20 + a12 * b21 + a22 * b22,
    };
}

template <typename T, qualifier Q>
GLM_FUNC_QUALIFIER GLM_CONSTEXPR mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> operator*(
    mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> const& m1, mat<3, 3, rayx::detail::complex::tcomplex<T>, Q> const& m2) {
    using C = rayx::detail::complex::tcomplex<T>;

    C const a00 = m1[0][0], a01 = m1[0][1], a02 = m1[0][2];
    C const a10 = m1[1][0], a11 = m1[1][1], a12 = m1[1][2];
    C const a20 = m1[2][0], a21 = m1[2][1], a22 = m1[2][2];

    C const b00 = m2[0][0], b01 = m2[0][1], b02 = m2[0][2];
    C const b10 = m2[1][0], b11 = m2[1][1], b12 = m2[1][2];
    C const b20 = m2[2][0], b21 = m2[2][1], b22 = m2[2][2];

    return mat<3, 3, C, Q>{
        a00 * b00 + a10 * b01 + a20 * b02, a01 * b00 + a11 * b01 + a21 * b02, a02 * b00 + a12 * b01 + a22 * b02,
        a00 * b10 + a10 * b11 + a20 * b12, a01 * b10 + a11 * b11 + a21 * b12, a02 * b10 + a12 * b11 + a22 * b12,
        a00 * b20 + a10 * b21 + a20 * b22, a01 * b20 + a11 * b21 + a21 * b22, a02 * b20 + a12 * b21 + a22 * b22,
    };
}

}  // namespace glm
