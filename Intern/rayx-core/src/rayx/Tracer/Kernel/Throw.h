/**
 *  @file
 *  @brief Diagnostics from inside a kernel. Ported from old/Shader/Throw.h unchanged.
 *
 *  Host code uses the Error.h exceptions and the Logging.h macros; neither works in a kernel, so
 *  these print and trap instead. `printf` and `assert` are both available in CUDA device code.
 *  See other/Diagnostics.md for which to reach for.
 *
 *  `RAYX_DEBUG_MODE` comes from Intern/rayx-core/CMakeLists.txt and is set for the Debug and
 *  RelWithDebInfo configurations, so the `_debug_*` forms vanish in a release build.
 *
 *  TODO: these report a bug in rayx, but a kernel also needs to report a broken *beamline* -- bad
 *  material index, empty energy range, see the open questions in RefractiveIndex.cpp. That needs a
 *  channel back to the host rather than a printf, and is not part of this migration.
 */

#pragma once

#include <cassert>
#include <cstdio>

#define _throw(string, ...)                                                                       \
    do {                                                                                          \
        printf("Error occurred while executing kernel: " string "\n" __VA_OPT__(, ) __VA_ARGS__); \
        assert(false);                                                                            \
    } while (0)

#define _assert(condition, string, ...) \
    if (!(condition)) _throw("assert(" #condition "): " string __VA_OPT__(, ) __VA_ARGS__)

#define _warn(condition, string, ...) \
    if (!(condition)) printf("Warning occurred while executing kernel: " string "\n" __VA_OPT__(, ) __VA_ARGS__)

#ifdef RAYX_DEBUG_MODE
#define _debug_throw(string, ...)             _throw(string __VA_OPT__(, ) __VA_ARGS__)
#define _debug_assert(condition, string, ...) _assert(condition, string __VA_OPT__(, ) __VA_ARGS__)
#define _debug_warn(condition, string, ...)   _warn(condition, string __VA_OPT__(, ) __VA_ARGS__)
#else
#define _debug_throw(string, ...) \
    do {                          \
    } while (false)
#define _debug_assert(condition, string, ...) \
    do {                                      \
    } while (false)
#define _debug_warn(condition, string, ...) \
    do {                                    \
    } while (false)
#endif
