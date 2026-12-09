cmake_minimum_required(VERSION 3.25 FATAL_ERROR)
include(CheckLanguage)

# --- glm ---
# rayx's api uses glm's types, so rayx and a project including it must share one glm. A project that has its own glm
# defines glm::glm before including rayx, and rayx is compiled against that one; it has to be a glm rayx compiles with,
# which is tested only for the submodule's version. Otherwise rayx adds the submodule, header only, as glm::glm, which
# the project can link too.
if(NOT TARGET glm::glm)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)  # let the variables below set glm's options
    set(GLM_BUILD_LIBRARY OFF)
    set(GLM_BUILD_TESTS OFF)
    set(GLM_BUILD_INSTALL OFF)
    # glm requires cmake 3.6, which cmake 4 warns about on every configure; treat it as 3.10, the oldest without
    set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
    add_subdirectory(glm EXCLUDE_FROM_ALL)
    unset(CMAKE_POLICY_VERSION_MINIMUM)
endif()

# --- alpaka ---

# the backend switches are read by alpaka here and by rayx-core in Intern/: set them in this directory and its parent,
# as normal variables, so that they do not end up in the cache of a project including rayx. alpaka declares them with
# option(), which keeps a normal variable that is already set
macro(rayx_set_backend name value)
    set(${name} ${value})
    set(${name} ${value} PARENT_SCOPE)
endmacro()

# alpaka serial backend: always part of the build, next to openmp when that is found, so the two cpu backends can be
# compared within one build
rayx_set_backend(alpaka_ACC_CPU_B_SEQ_T_SEQ_ENABLE ON)

# alpaka openmp backend
if(RAYX_ENABLE_OPENMP)
    find_package(OpenMP COMPONENTS CXX)
    if(OpenMP_CXX_FOUND)
       rayx_set_backend(alpaka_ACC_CPU_B_OMP2_T_SEQ_ENABLE ON)
    else()
        if(RAYX_REQUIRE_OPENMP)
            message(FATAL_ERROR "No OpenMP CXX compiler found by CMake, but 'RAYX_REQUIRE_OPENMP is set.'")
        else()
            message(WARNING "No OpenMP CXX compiler found by CMake. OpenMP support will be disabled.'")
        endif()

        rayx_set_backend(alpaka_ACC_CPU_B_OMP2_T_SEQ_ENABLE OFF)
    endif()
else() # setting could be cached so force it off
    rayx_set_backend(alpaka_ACC_CPU_B_OMP2_T_SEQ_ENABLE OFF)
endif()

# alpaka cuda backend
if(RAYX_ENABLE_CUDA)
    check_language(CUDA)
    if(CMAKE_CUDA_COMPILER)
        if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
            # This is a set of GPU architechtures, that we compile the device code for
            # A list of relevant GPUs can be found at: https://developer.nvidia.com/cuda-gpus
            set(RAYX_DEFAULT_CUDA_ARCHITECTURES "all-major")

            message(STATUS "Configuration for cuda architectures was not provided. Defaulting to CMAKE_CUDA_ARCHITECTURES=\"${RAYX_DEFAULT_CUDA_ARCHITECTURES}\"")
            set(CMAKE_CUDA_ARCHITECTURES "${RAYX_DEFAULT_CUDA_ARCHITECTURES}" CACHE STRING "Device code gets compiled for specific cuda architectures" FORCE)
        endif()
        message(STATUS "Compiling device code for cuda architectures: \"${CMAKE_CUDA_ARCHITECTURES}\"")

        rayx_set_backend(alpaka_ACC_GPU_CUDA_ENABLE ON)
        rayx_set_backend(alpaka_RELOCATABLE_DEVICE_CODE ON)
        rayx_set_backend(alpaka_DISABLE_VENDOR_RNG ON)
    else()
        if(RAYX_REQUIRE_CUDA)
            message(FATAL_ERROR "Cuda compiler was not found by CMake. Option 'RAYX_REQUIRE_CUDA' is set. Terminating.")
        else()
            message(WARNING "Cuda compiler was not found by CMake. GPU tracer will be disabled.")
        endif()
    endif()
else() # setting could be cached so force it off
    rayx_set_backend(alpaka_ACC_GPU_CUDA_ENABLE OFF)
    rayx_set_backend(alpaka_RELOCATABLE_DEVICE_CODE OFF)
endif()

set(CMAKE_CUDA_RUNTIME_LIBRARY "Static")
# EXCLUDE_FROM_ALL: alpaka is only needed to build rayx-core, its install rules must not end up in an install
add_subdirectory(alpaka EXCLUDE_FROM_ALL)

# --- HDF5 --- (optional)
if(RAYX_ENABLE_H5)
    # REQUIRED only on request: without it, a missing HDF5 disables the h5 format below instead of failing
    if(RAYX_REQUIRE_H5)
        find_package(HDF5 GLOBAL REQUIRED COMPONENTS C)
    else()
        find_package(HDF5 GLOBAL COMPONENTS C)
    endif()
    if(HDF5_FOUND)
        set(RAYX_H5_ENABLED ON PARENT_SCOPE)
        set(RAYX_HDF5_LIBRARIES ${HDF5_LIBRARIES} PARENT_SCOPE)
        set(RAYX_HDF5_INCLUDE_DIRS ${HDF5_INCLUDE_DIRS} PARENT_SCOPE)
        set(RAYX_HDF5_DEFINITIONS ${HDF5_DEFINITIONS} PARENT_SCOPE)

        set(HIGHFIVE_FIND_HDF5 OFF)
        add_subdirectory(highfive EXCLUDE_FROM_ALL)
    else()
        if(RAYX_REQUIRE_H5)
            message(FATAL_ERROR "Library 'HDF5' was not found CMake, but option 'RAYX_REQUIRE_H5' is set. Terminating.")
        else()
            message(WARNING "Library 'HDF5' was not found by CMake. H5 file format will be disabled.")
        endif()
    endif()
endif()

if (RAYX_BUILD_RAYX_TESTS)
    set(gtest_force_shared_crt ON)  # always use msvcrt.dll
    set(INSTALL_GTEST OFF)
    set(INSTALL_GMOCK OFF)

    add_subdirectory(googletest)
endif()

# --- CLI11 ---
if (RAYX_BUILD_RAYX_CLI)
    set(CLI11_SANITIZERS OFF)
    set(CLI11_BUILD_DOCS OFF)
    set(CLI11_BUILD_TESTS OFF)
    set(CLI11_BUILD_EXAMPLES OFF)
    set(CLI11_BUILD_EXAMPLES_JSON OFF)
    set(CLI11_SINGLE_FILE_TESTS OFF)
    set(CLI11_INSTALL OFF)
    set(CLI11_FORCE_LIBCXX OFF)
    set(CLI11_CUDA_TESTS OFF)
    set(CLI11_CLANG_TIDY OFF)
    add_subdirectory(CLI11)
endif()
