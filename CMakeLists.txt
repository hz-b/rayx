cmake_minimum_required(VERSION 3.24 FATAL_ERROR)

# ---- Project ----
project(RAYX VERSION 1.1.0)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CUDA_STANDARD 20)
set(CMAKE_CUDA_STANDARD_REQUIRED ON)
# ------------------

# ---- Options ----
# installing and packaging rayx: on when rayx is built on its own, off when another project includes it (FetchContent,
# add_subdirectory), which can turn it on to ship librayx-core and its data with its own install
option(RAYX_INSTALL "This option adds rayx's install rules and its CPack configuration." ${PROJECT_IS_TOP_LEVEL})
option(RAYX_WERROR "add -Werror option. Warning will be treated as errors." OFF) # inactive per default
if (RAYX_WERROR)
    message(STATUS "Werror mode is active. Warnings will be treated as errors.")
endif()

option(RAYX_ENABLE_CUDA "This option enables the search for CUDA. Project will be compiled without cuda if not found." ON)
option(RAYX_REQUIRE_CUDA "If option 'RAYX_ENABLE_CUDA' is ON, this option will add the requirement that cuda must be found." OFF)
option(RAYX_ENABLE_OPENMP "This option enables the search for OPENMP. Project will be compiled without openmp if not found." ON)
option(RAYX_REQUIRE_OPENMP "If option 'RAYX_ENABLE_OPENMP' is ON, this option will add the requirement that openmp must be found." OFF)
option(RAYX_ENABLE_H5 "This option enables the search for HDF5. Project will be compiled without HDF5 if not found." ON)
option(RAYX_REQUIRE_H5 "If option 'RAYX_ENABLE_H5' is ON, this option will add the requirement that HDF5 must be found." OFF)
option(RAYX_BUILD_RAYX_CLI "This option builds the RAYX command line interface." OFF)
option(RAYX_BUILD_RAYX_TESTS "This option builds the RAYX test suite." OFF)
option(RAYX_STATIC_LIB "This option builds 'rayx-core' as a static library." OFF)
# off by default: an instrumented program writes default.profraw into the directory it runs in
option(RAYX_ENABLE_COVERAGE "This option instruments Clang Debug builds for llvm-cov code coverage." OFF)
option(RAYX_KERNEL_DEBUG "This option makes nvcc report register and memory use per kernel, and adds line info for profiling device code." OFF)
set(RAYX_CUSTOM_DATA_DIR "" CACHE PATH "This option overrides the directory the data (e.g. the material tables) is installed to and looked up in. Empty for the platform default.")
# ------------------


# ---- RAYX directory ----
# rayx's own source and build directories. Never CMAKE_SOURCE_DIR or CMAKE_BINARY_DIR: those are the including
# project's when rayx is a subproject
set(RAYX_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(RAYX_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR})
# ------------------------

# ---- Build options ----
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${RAYX_BINARY_DIR}/bin/release)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_RELEASE ${RAYX_BINARY_DIR}/lib/release)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_RELEASE ${RAYX_BINARY_DIR}/lib/release)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${RAYX_BINARY_DIR}/bin/debug)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_DEBUG ${RAYX_BINARY_DIR}/lib/debug)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_DEBUG ${RAYX_BINARY_DIR}/lib/debug)
# ------------------

# ------------------------

# ---- Code Coverage ----
set(CMAKE_MODULE_PATH ${RAYX_SOURCE_DIR}/Extern/cmake)
# ------------------

# Disable GoogleTest installation
set(INSTALL_GTEST OFF CACHE BOOL "Disable installation of GoogleTest" FORCE)
set(INSTALL_GMOCK OFF CACHE BOOL "Disable installation of GoogleMock" FORCE)

# Install directories
if(APPLE)
    set(INSTALL_DATA_DIR "Library/Application Support/${PROJECT_NAME}")
elseif(UNIX AND NOT APPLE)
    set(INSTALL_DATA_DIR "share/${PROJECT_NAME}")
elseif(WIN32)
    set(INSTALL_DATA_DIR ".")
endif()

if(RAYX_CUSTOM_DATA_DIR)
    set(INSTALL_DATA_DIR ${RAYX_CUSTOM_DATA_DIR})
endif()
# ------------------


# ---- Tests ----
if(RAYX_BUILD_RAYX_TESTS)
    enable_testing()
endif()
# ------------------

# ---- Data ----
# rayx_copy_data(<target>): copies rayx's data (Data/, the material tables) next to <target>'s file after each build,
# where rayx finds it (see rayx/Io/Locate.h). For a project including rayx: call it for an executable linking
# librayx-core statically, and for anything that is moved or packaged together with its data, e.g. a python module.
function(rayx_copy_data target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Data $<TARGET_FILE_DIR:${target}>/Data
        COMMENT "Copying rayx's data next to ${target}")
endfunction()
# ------------------

# ---- Subdirectories ----
add_subdirectory(Extern)
add_subdirectory(Intern)
# ------------------

# ---- CPack ----
# once, after every install rule
if(RAYX_INSTALL)
    set(CPACK_PROJECT_NAME ${PROJECT_NAME})
    set(CPACK_RESOURCE_FILE_LICENSE "${RAYX_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGE_DESCRIPTION "${PROJECT_NAME} - For simulating and designing beamlines at synchrotron light sources")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_NAME} - For simulating and designing beamlines at synchrotron light sources")
    set(CPACK_PACKAGE_VENDOR "Helmhotz-Zentrum Berlin")
    set(CPACK_PACKAGE_CONTACT "jannis.maier@helmholtz-berlin.de")
    include(InstallRequiredSystemLibraries)
    include(CPack)
endif()
# ------------------
