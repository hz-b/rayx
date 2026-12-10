# Using rayx in your Project

rayx is a C++ library, built from source as part of the project using it. [Getting Started](03-Getting-Started.md)
shows a first program; this page covers the build.

For Python, the [rayx Python bindings](https://pypi.org/project/rayx/) are installed with `pip install rayx`.

## Requirements

- CMake 3.25 or newer and a C++20 compiler: GCC 14 and Clang 21 are tested
- optional: OpenMP, for tracing on all cores of the CPU
- optional: CUDA, for tracing on an NVIDIA GPU, with GCC as host compiler
- optional: HDF5, for writing results to hdf5 files

Without OpenMP and CUDA, rayx traces on a single CPU thread.

## Including rayx

With `FetchContent`, which downloads rayx and its submodules at configure time:

```cmake
include(FetchContent)
FetchContent_Declare(rayx
    GIT_REPOSITORY https://github.com/hz-b/rayx.git
    GIT_TAG        <a release tag or commit>)
FetchContent_MakeAvailable(rayx)

target_link_libraries(my_program PRIVATE rayx::lib)
```

Or as a git submodule (`git submodule add https://github.com/hz-b/rayx.git`, then `git submodule update --init
--recursive`) with `add_subdirectory(rayx)` in place of the FetchContent lines.

Linking `rayx::lib` gives your target rayx's headers, `#include <rayx/rayx.h>`, and glm, whose vector and matrix types
the api uses. Include only `rayx/rayx.h`: every other header is internal and may change.

### Options

Set them before `FetchContent_MakeAvailable` or `add_subdirectory`, e.g. `set(RAYX_ENABLE_CUDA OFF)`:

| Option | Default | |
|---|---|---|
| `RAYX_ENABLE_OPENMP` | `ON` | trace on the CPU with OpenMP, if found |
| `RAYX_REQUIRE_OPENMP` | `OFF` | fail the configuration if OpenMP is not found |
| `RAYX_ENABLE_CUDA` | `ON` | trace on the GPU with CUDA, if found |
| `RAYX_REQUIRE_CUDA` | `OFF` | fail the configuration if CUDA is not found |
| `CMAKE_CUDA_ARCHITECTURES` | `all-major` | the GPU architectures to compile for |
| `RAYX_ENABLE_H5` | `ON` | write hdf5 files, if HDF5 is found |
| `RAYX_REQUIRE_H5` | `OFF` | fail the configuration if HDF5 is not found |
| `RAYX_STATIC_LIB` | `OFF` | build `librayx.a` instead of the shared `librayx.so` / `rayx.dll` |
| `RAYX_INSTALL` | `OFF` when included | add rayx's install rules to your install: the library and its data |

Which backends a build has is visible to your code as `RAYX_OPENMP_ENABLED`, `RAYX_CUDA_ENABLED` and
`RAYX_H5_ENABLED`.

### glm

rayx's api uses glm's types, so rayx and your project must use the same glm. If your project has its own glm, define
the target `glm::glm` before including rayx, and rayx is compiled against it. Otherwise rayx brings its own as
`glm::glm`, which your project can link too.

## rayx's data

rayx reads the material tables from a directory `Data/` at runtime. It looks, in this order,

1. in the directories added with `rayx::addDataDirectory`, before the first trace
2. next to the rayx library, where building rayx puts them
3. at `<prefix>/share/RAYX/Data` next to an installed `<prefix>/lib/librayx.so`
4. next to the running executable

With rayx as a shared library, this works without anything to do. Linked statically, rayx is part of your executable,
so the data has to be next to that: `rayx_copy_data(my_program)` in your CMake copies it there after each build. The
same goes for anything you move or package along with rayx, e.g. a python module.

If no directory holds the data, the first trace throws `rayx::InvalidInputError`, naming every directory it searched.

## nix

The repository's flake builds the library: `nix build git+https://github.com/hz-b/rayx` (or `...#rayx-cuda`) gives
`lib/librayx.so` and `share/RAYX/Data`.
