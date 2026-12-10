/**
 *  @file
 *  @brief Running a device function inside a kernel, on a given backend.
 *
 *  Kernel code compiles in two passes, for the host and for the device, and the two can differ: other math libraries,
 *  FMA contraction, a host only function that slipped into device code. Calling a kernel function from a test on the
 *  host only checks the host pass. This runs it inside a real kernel instead:
 *
 *      struct Square {
 *          ALPAKA_FN_ACC double operator()(const int i) const { return double(i) * i; }
 *      };
 *      const auto results = rayx::test::runOnDevice<double>(DeviceType::Cuda, Square{}, 100);  // results[i] == i * i
 *
 *  The functor is copied to the device, so it holds values, not pointers into host memory. Its result type must be
 *  trivially copyable.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <vector>

#include "rayx/detail/Tracer/Backends.h"
#include "rayx/detail/Tracer/DeviceConfig.h"
#include "rayx/detail/Tracer/Pipeline/Device.h"

namespace rayx::test {

namespace detail {

template <typename Out, typename Fn>
struct EvalKernel {
    template <typename Acc>
    ALPAKA_FN_ACC void operator()(const Acc& acc, Out* out, const Fn fn, const int n) const {
        const auto i = static_cast<int>(alpaka::getIdx<alpaka::Grid, alpaka::Threads>(acc)[0]);
        if (i < n) out[i] = fn(i);
    }
};

template <typename AccTag, typename Out, typename Fn>
std::vector<Out> runOnTag(const Fn& fn, const int n) {
    using Acc = alpaka::TagToAcc<AccTag, alpaka::DimInt<1>, int32_t>;

    const auto devHost = alpaka::getDevByIdx(alpaka::PlatformCpu{}, 0);
    const auto devAcc  = alpaka::getDevByIdx(alpaka::Platform<Acc>{}, 0);
    auto q             = rayx::detail::TraceQueue<Acc>(devAcc);

    auto d_out = alpaka::allocBuf<Out, int32_t>(devAcc, n);
    rayx::detail::execWithValidWorkDiv<Acc>(devAcc, q, n, EvalKernel<Out, Fn>{}, alpaka::getPtrNative(d_out), fn, n);

    std::vector<Out> out(static_cast<size_t>(n));
    alpaka::memcpy(q, alpaka::createView(devHost, out.data(), n), d_out, n);
    alpaka::wait(q);
    return out;
}

}  // namespace detail

/// fn(0) .. fn(n - 1), each evaluated by its own thread of a kernel on the first device of `backend`
template <typename Out, typename Fn>
std::vector<Out> runOnDevice(const DeviceType backend, const Fn& fn, const int n) {
    static_assert(std::is_trivially_copyable_v<Out>, "the results are copied back from the device byte for byte");
#define X(TYPE, TAG) \
    if (backend == TYPE) return detail::runOnTag<TAG, Out>(fn, n);
    RAYX_DETAIL_FOR_EACH_COMPILED_BACKEND(X)
#undef X
    throw std::invalid_argument("runOnDevice: this build has no such backend");
}

}  // namespace rayx::test
