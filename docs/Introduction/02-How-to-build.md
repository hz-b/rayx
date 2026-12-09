# How to Build

This page is for working on rayx itself. To use rayx in your own program, see
[Using rayx in your project](02-How-to-install.md).

## Cloning the Repository

`git clone --recurse-submodules https://github.com/hz-b/rayx.git`

or with SSH: `git clone --recurse-submodules git@github.com:hz-b/rayx.git`

## Prerequisites

- CMake 3.25 or newer, Ninja recommended
- a C++23 compiler: GCC 14 and Clang 21 are the ones tested
- optional: OpenMP, for tracing on all cores of the CPU
- optional: CUDA, for tracing on an NVIDIA GPU. nvcc needs a GCC it supports as host compiler; Clang is not supported
  as CUDA compiler
- optional: HDF5, for the hdf5 file format

### With nix

The flake provides one development shell per supported compiler, with every dependency:

```bash
nix develop -i            # GCC 14
nix develop -i .#clang21  # Clang 21
nix develop -i .#gcc14-cuda  # GCC 14 with nvcc
```

`-i` keeps libraries installed on your system out of the shell, so that CMake does not mix them with the shell's.

### Ubuntu

`sudo apt install cmake ninja-build g++ libhdf5-dev`

### Fedora

`sudo dnf install cmake ninja-build gcc-c++ hdf5-devel`

### Windows

Install [CMake](https://cmake.org/download/), [Visual Studio](https://visualstudio.microsoft.com/downloads/) with its
C++ compiler, and optionally [HDF5](https://www.hdfgroup.org/downloads/hdf5/) and
[CUDA](https://developer.nvidia.com/cuda-downloads).

## Building

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DRAYX_BUILD_RAYX_TESTS=ON
cmake --build build
```

The library lands in `build/lib/release/` (`build/lib/debug/` for a Debug build), the test binary in `build/bin/...`,
each with the material data `Data/` beside it.

### CMake options

| Option | Default | |
|---|---|---|
| `RAYX_ENABLE_OPENMP` | `ON` | trace on the CPU with OpenMP, if found |
| `RAYX_REQUIRE_OPENMP` | `OFF` | fail the configuration if OpenMP is not found |
| `RAYX_ENABLE_CUDA` | `ON` | trace on the GPU with CUDA, if found |
| `RAYX_REQUIRE_CUDA` | `OFF` | fail the configuration if CUDA is not found |
| `CMAKE_CUDA_ARCHITECTURES` | `all-major` | the GPU architectures to compile for |
| `RAYX_ENABLE_H5` | `ON` | the hdf5 file format, if HDF5 is found |
| `RAYX_REQUIRE_H5` | `OFF` | fail the configuration if HDF5 is not found |
| `RAYX_STATIC_LIB` | `OFF` | build `librayx.a` instead of the shared library |
| `RAYX_BUILD_RAYX_TESTS` | `OFF` | build the test binary `rayx-lib-tests` |
| `RAYX_INSTALL` | `ON` | install rules and CPack: the library and its data |
| `RAYX_WERROR` | `OFF` | treat warnings as errors |

### Using compile.sh

On a UNIX-like system, `./compile.sh` configures `build/` with the tests and builds it:

- `--release`: build in Release mode (default: Debug)
- `--cuda`: build with CUDA (default: without), e.g. `CXX=g++-14 ./compile.sh --cuda`
- `--no-openmp`: build without OpenMP
- `--clean`: delete the build directory first
- `--target=NAME`: build only the target NAME, e.g. `--target=rayx-lib`
- `--list-targets`: list the targets of an existing build directory

## Testing

```bash
ctest --test-dir build
```

or run `rayx-lib-tests` directly. [The tests' README](https://github.com/hz-b/rayx/blob/master/Intern/rayx-lib/tests/README.md)
describes the layers they are organized in and how to run one of them.
