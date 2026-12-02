#pragma once

/**
 *  Macros whose value depends on *how* rayx is built rather than on what the code says.
 *
 *  There is one question so far: is the rayx library being compiled, or is someone including its
 *  headers to use it? `RAYX_BUILD_DLL` answers it -- the build system defines it while compiling
 *  the library target, and nobody else sees it. `RAYX_API` then marks everything that has to stay
 *  visible across the library boundary: exported while building, imported while consuming.
 *
 *  Put a macro here when its definition comes from the build, and nowhere else.
 */

#if defined(RAYX_BUILD_DLL)
#if defined(_MSC_VER)
#define RAYX_API __declspec(dllexport)
#else
#define RAYX_API __attribute__((visibility("default")))
#endif
#else
#if defined(_MSC_VER)
// NOTE: a static build on msvc lands here too and gets dllimport, which is wrong -- it needs a
// build flag of its own to tell the two apart. inherited from the old Core.h, unchanged on purpose.
#define RAYX_API __declspec(dllimport)
#else
#define RAYX_API
#endif
#endif
