/**
 *  @file
 *  @brief Diagnostics from inside a kernel.
 *
 *  Host code uses the Error.h exceptions and the Logging.h macros; neither works in a kernel, so
 *  these print and trap instead. `printf` and `assert` are both available in CUDA device code.
 *  See other/Diagnostics.md for which to reach for.
 *
 *  `RAYX_DETAIL_DEBUG_MODE` comes from Intern/rayx-core/CMakeLists.txt and is set for the Debug and
 *  RelWithDebInfo configurations, so the `RAYX_DETAIL_KERNEL_DEBUG_*` forms vanish in a release build.
 *
 *  TODO: these report a bug in rayx, but a kernel also needs to report a broken *beamline* -- bad
 *  material index, empty energy range, see the open questions in RefractiveIndex.cpp. That needs a
 *  channel back to the host rather than a printf.
 */

#pragma once

#include <cassert>
#include <cstdio>

#define RAYX_DETAIL_KERNEL_THROW(string, ...)                                                     \
    do {                                                                                          \
        printf("Error occurred while executing kernel: " string "\n" __VA_OPT__(, ) __VA_ARGS__); \
        assert(false);                                                                            \
    } while (0)

#define RAYX_DETAIL_KERNEL_ASSERT(condition, string, ...) \
    if (!(condition)) RAYX_DETAIL_KERNEL_THROW("assert(" #condition "): " string __VA_OPT__(, ) __VA_ARGS__)

#define RAYX_DETAIL_KERNEL_WARN(condition, string, ...) \
    if (!(condition)) printf("Warning occurred while executing kernel: " string "\n" __VA_OPT__(, ) __VA_ARGS__)

#ifdef RAYX_DETAIL_DEBUG_MODE
#define RAYX_DETAIL_KERNEL_DEBUG_THROW(string, ...)             RAYX_DETAIL_KERNEL_THROW(string __VA_OPT__(, ) __VA_ARGS__)
#define RAYX_DETAIL_KERNEL_DEBUG_ASSERT(condition, string, ...) RAYX_DETAIL_KERNEL_ASSERT(condition, string __VA_OPT__(, ) __VA_ARGS__)
#define RAYX_DETAIL_KERNEL_DEBUG_WARN(condition, string, ...)   RAYX_DETAIL_KERNEL_WARN(condition, string __VA_OPT__(, ) __VA_ARGS__)
#else
#define RAYX_DETAIL_KERNEL_DEBUG_THROW(string, ...) \
    do {                                            \
    } while (false)
#define RAYX_DETAIL_KERNEL_DEBUG_ASSERT(condition, string, ...) \
    do {                                                        \
    } while (false)
#define RAYX_DETAIL_KERNEL_DEBUG_WARN(condition, string, ...) \
    do {                                                      \
    } while (false)
#endif
