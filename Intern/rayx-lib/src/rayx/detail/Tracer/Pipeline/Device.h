/**
 *  @file
 *  @brief The device plumbing every stage of the pipeline shares: the queue, reusable buffers and launching a kernel.
 */

#pragma once

#include <alpaka/alpaka.hpp>
#include <cstdint>
#include <glm/glm.hpp>
#include <optional>
#include <utility>

#include "rayx/detail/Rays.h"
#include "rayx/detail/Tracer/Kernel/RaysView.h"

namespace rayx::detail {

// TODO: make non-blocking
template <typename Acc>
using TraceQueue = alpaka::Queue<Acc, alpaka::Blocking>;

template <typename Acc, typename T>
using OptBuf = std::optional<alpaka::Buf<Acc, T, alpaka::DimInt<1>, int32_t>>;
template <typename T>
using OptBufHost = std::optional<alpaka::Buf<alpaka::DevCpu, T, alpaka::DimInt<1>, int32_t>>;

/// one optional device buffer per ray attribute; only the recorded attributes are allocated
template <typename Acc>
struct RaysBuf {
#define X(snake, upper_snake, camel, pascal, type) OptBuf<Acc, type> camel;
    RAYX_RAY_ATTRS(X)
#undef X
};

inline int nextPowerOfTwo(const int value) { return static_cast<int>(glm::pow(2, glm::ceil(glm::log(value) / glm::log(2)))); }

/// grows `buf` to hold at least `size` elements, rounded up to a power of two so that it is reused across batches
template <typename Queue, typename Buf>
void allocOptBuf(Queue& q, std::optional<Buf>& buf, const int size) {
    using Elem = alpaka::Elem<Buf>;
    using Idx  = alpaka::Idx<Buf>;

    const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
    if (shouldAlloc) buf = alpaka::allocAsyncBufIfSupported<Elem, Idx>(q, nextPowerOfTwo(size));
}

/// the host counterpart of allocOptBuf
template <typename Buf>
void allocOptBufHost(alpaka::DevCpu devHost, std::optional<Buf>& buf, const int size) {
    using Elem = alpaka::Elem<Buf>;
    using Idx  = alpaka::Idx<Buf>;

    const auto shouldAlloc = !buf || alpaka::getExtents(*buf)[0] < size;
    if (shouldAlloc) buf = alpaka::allocBuf<Elem, Idx>(devHost, nextPowerOfTwo(size));
}

template <typename Queue, typename Acc>
void allocRaysBuf(Queue& q, RaysBuf<Acc>& rays, const int size, RayAttrMask attrRecordMask) {
#define X(snake, upper_snake, camel, pascal, type) \
    if (containsAnyOf(attrRecordMask, RayAttrMask::pascal)) allocOptBuf(q, rays.camel, size);
    RAYX_RAY_ATTRS(X)
#undef X
}

/// the attribute pointers of `raysBuf`, nullptr for the ones that are not allocated
template <typename Acc>
RaysView createView(RaysBuf<Acc>& raysBuf) {
    RaysView view;
#define X(snake, upper_snake, camel, pascal, type) view.camel = raysBuf.camel ? alpaka::getPtrNative(*raysBuf.camel) : nullptr;
    RAYX_RAY_ATTRS(X)
#undef X
    return view;
}

/// launches `kernel` with one thread per element, on a work division alpaka considers valid for it
template <typename Acc, typename DevAcc, typename Queue, typename Kernel, typename... Args>
void execWithValidWorkDiv(DevAcc devAcc, Queue q, const int numElements, const Kernel& kernel, Args&&... args) {
    const auto conf = alpaka::KernelCfg<Acc>{
        .gridElemExtent                        = numElements,
        .threadElemExtent                      = 1,
        .blockThreadMustDivideGridThreadExtent = false,
    };

    const auto workDiv = alpaka::getValidWorkDiv(conf, devAcc, kernel, std::forward<Args>(args)...);
    alpaka::exec<Acc>(q, workDiv, kernel, std::forward<Args>(args)...);
}

}  // namespace rayx::detail
