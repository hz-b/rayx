cmake_minimum_required(VERSION 3.24 FATAL_ERROR)

# ---- for files compiled with cuda compiler, prepend -Xcompiler flags ----
function(prepend_xcompiler FLAG_LIST PREPENDED_FLAG_LIST)
    set(SRC ${${FLAG_LIST}})
    foreach(FLAG ${SRC})
        set(DST ${DST} -Xcompiler="${FLAG}")
    endforeach()
    set(${PREPENDED_FLAG_LIST} ${DST} PARENT_SCOPE)
endfunction()

function(alpaka_target In_Name)
    if(alpaka_ACC_GPU_CUDA_ENABLE)
        enable_language(CUDA)
        # We have to set this here since CUDA_SEPARABLE_COMPILATION is not propagated by the alpaka::alpaka target.
        if(alpaka_RELOCATABLE_DEVICE_CODE STREQUAL ON)
            set_property(TARGET ${In_Name} PROPERTY CUDA_SEPARABLE_COMPILATION ON)
        elseif(alpaka_RELOCATABLE_DEVICE_CODE STREQUAL OFF)
            set_property(TARGET ${In_Name} PROPERTY CUDA_SEPARABLE_COMPILATION OFF)
        endif()
    endif()
endfunction()

function(alpaka_source)
    if(alpaka_ACC_GPU_CUDA_ENABLE)
        enable_language(CUDA)
        foreach(_file ${ARGN})
            if((${_file} MATCHES "\\.cpp$") OR
               (${_file} MATCHES "\\.cxx$") OR
               (${_file} MATCHES "\\.cu$")
            )
                set_source_files_properties(${_file} PROPERTIES LANGUAGE CUDA)
            endif()
        endforeach()
    endif()
endfunction()

# ---- Code Coverage ----
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_BUILD_TYPE STREQUAL "Debug" AND RAYX_ENABLE_COVERAGE)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fprofile-instr-generate -fcoverage-mapping")
    message("Building with llvm-cov support")
endif()

# -----------------------

# ---- Target setup ----
# Everything a target compiled from rayx-core's sources needs: the library itself, and the test binary, which builds
# the same sources so that it can reach the internals the shared library hides.
set(RAYX_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})

function(rayx_core_setup_target target)
    alpaka_target(${target})

    # -----OpenMP--------
    find_package(OpenMP)

    if(OpenMP_CXX_FOUND)
        target_link_libraries(${target} PRIVATE OpenMP::OpenMP_CXX)
        prepend_xcompiler(OpenMP_CXX_FLAGS OpenMP_CUDA_FLAGS)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:${OpenMP_CUDA_FLAGS}>)
    else()
        message(STATUS "OpenMP not found")
    endif()

    # -------------------

    # ---- Device code ----
    # The kernel reads std::variant and std::optional in device code: variants through std::holds_alternative and
    # std::get_if, optionals through operator bool and operator*. Those are constexpr but host only, so nvcc rejects them
    # without this flag. Never use std::visit, std::get or optional::value() in device code: each pulls in a throw helper
    # that is not constexpr, which the flag does not cover. alpaka 3.0 adds the flag itself, so this becomes redundant
    # after that upgrade.
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--expt-relaxed-constexpr>)

    # ---------------------

    # ---- Warnings ----
    if(MSVC)
        message(STATUS "MSVC")

        set(MSVC_CXX_FLAGS /W3) # enable warning level 3
        list(APPEND MSVC_CXX_FLAGS /wd4251) # disable warnings related to missing DLL export annotation on members of exported classes
        list(APPEND MSVC_CXX_FLAGS /wd4267) # disable warnings related to narrowing conversion
        list(APPEND MSVC_CXX_FLAGS /Zc:preprocessor) # enable __VA_OPT__
        if(RAYX_WERROR)
            list(APPEND MSVC_CXX_FLAGS /WX) # handle warnings as errors
        endif()
        prepend_xcompiler(MSVC_CXX_FLAGS MSVC_CUDA_FLAGS)
        list(APPEND MSVC_CUDA_FLAGS --diag-suppress 1394) # disable warnings related to missing DLL export annotation on members of exported classes

        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${MSVC_CXX_FLAGS}>)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:${MSVC_CUDA_FLAGS}>)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        message(STATUS "GCC or Clang")

        target_compile_options(${target} PRIVATE -Wall -Wextra)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>)

        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fvisibility=hidden>)
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-Xcompiler="-fvisibility=hidden">)

        if(RAYX_KERNEL_DEBUG)
            # print cuda device function properties
            target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-Xptxas="-v">)
            # generate line number information for  device code. usefull when profiling with nvidia nsight compute
            target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-lineinfo>)
        endif()

        # Enable werror if requested (mostly used for CI)
        if(RAYX_WERROR)
            target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Werror>)
            target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:-Werror all-warnings>)
        endif()
    endif()

    # ------------------

    # ---- H5 ----

    if(RAYX_H5_ENABLED)
        target_link_libraries(${target} PRIVATE ${RAYX_HDF5_LIBRARIES})
        target_include_directories(${target} SYSTEM PRIVATE ${RAYX_HDF5_INCLUDE_DIRS})
        target_compile_definitions(${target} PRIVATE ${RAYX_HDF5_DEFINITIONS})
        # public: tells users whether the h5 writer (rayx/Io/H5Writer.h) exists
        target_compile_definitions(${target} PUBLIC RAYX_H5_ENABLED)
    endif()

    # -------------

    # ---- Data ----
    # rayx finds its data next to the file its sources are compiled into (see rayx/Io/Locate.h): next to
    # librayx-core, and next to the test binary, which compiles them too
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${RAYX_SOURCE_DIR}/Data $<TARGET_FILE_DIR:${target}>/Data
        COMMENT "Copying Data next to ${target}")
    # dladdr, which finds the library's own file, lives in libdl on older glibc
    target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})

    # -----------------

    # ---- Defines ----
    # RAYX_DETAIL_* are for building rayx only and stay private; the public ones are part of the api.
    target_compile_definitions(${target}
        PRIVATE RAYX_DETAIL_BUILD_DLL
        PRIVATE RAYX_DETAIL_DATA_DIR="${INSTALL_DATA_DIR}"
        PRIVATE $<$<CONFIG:Debug>:RAYX_DETAIL_DEBUG_MODE>
        PRIVATE $<$<CONFIG:RelWithDebInfo>:RAYX_DETAIL_DEBUG_MODE>
        # glm::tvec/tmat over a complex scalar are only default constructible without the swizzle unions. public: it
        # changes how glm defines its vectors, whose types cross the api, so rayx and its users must agree on it
        PUBLIC GLM_FORCE_XYZW_ONLY
    )

    # public: tell users which backends this build of rayx was compiled with
    if(alpaka_ACC_GPU_CUDA_ENABLE)
        target_include_directories(${target} PRIVATE ${CMAKE_CUDA_TOOLKIT_INCLUDE_DIRECTORIES})
        target_compile_definitions(${target} PUBLIC RAYX_CUDA_ENABLED)
    endif()
    if(alpaka_ACC_CPU_B_OMP2_T_SEQ_ENABLE)
        target_compile_definitions(${target} PUBLIC RAYX_OPENMP_ENABLED)
    endif()

    # -----------------

    # ---- Dependencies ----
    target_include_directories(${target} PRIVATE ${RAYX_CORE_SOURCE_DIR}/src)
    target_include_directories(${target} SYSTEM INTERFACE ${RAYX_CORE_SOURCE_DIR}/src)
    # private: rayx's public headers use neither, so its users do not see them
    target_include_directories(${target} SYSTEM PRIVATE
        ${RAYX_CORE_SOURCE_DIR}/../../Extern/rapidxml/
        ${RAYX_CORE_SOURCE_DIR}/../../Extern/alpaka/include/
    )
    # public: the api uses glm's types
    target_link_libraries(${target} PUBLIC glm::glm)
    target_link_libraries(${target} PRIVATE alpaka::alpaka)
    if(RAYX_H5_ENABLED)
        target_link_libraries(${target} PRIVATE HighFive::HighFive)
    endif()

    # ------------------------
endfunction()

# ----------------------

# ---- Project ----
project(rayx-core VERSION ${RAYX_VERSION})
file(GLOB_RECURSE SOURCE ${PROJECT_SOURCE_DIR}/src/*.cpp)
# The translation units nvcc compiles. Everything under Tracer/ and nothing else: that is the
# boundary the kernel lives behind, and the only place alpaka::Complex and the device-side variant
# dispatch may appear. Note one nvcc TU instantiates the tracer for every compiled backend, so code
# in here must be device safe even for the OpenMP backend.
file(GLOB_RECURSE ALPAKA_SOURCE
    ${PROJECT_SOURCE_DIR}/src/rayx/Tracer/*.cpp
)

if(RAYX_STATIC_LIB)
    add_library(${PROJECT_NAME} STATIC ${SOURCE})
    set_target_properties(${PROJECT_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)
else()
    add_library(${PROJECT_NAME} SHARED ${SOURCE})
endif()

alpaka_source(${ALPAKA_SOURCE})
rayx_core_setup_target(${PROJECT_NAME})
# -----------------

# ---- Tests ----
if(RAYX_BUILD_RAYX_TESTS)
    add_subdirectory(tests)
endif()

# ---------------

# ---- Scripts ----
# Define the source and destination paths
set(SCRIPT_SRC_DIR "${RAYX_SOURCE_DIR}/Scripts/plot.py")
# Set the destination directory for the Scripts directory based on the build type
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SCRIPT_DST_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG}/Scripts/plot.py")
else()
    set(SCRIPT_DST_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE}/Scripts/plot.py")
endif()

# Copy the Scripts directory to the binary output directory after building
message(STATUS "Copying Scripts directory from ${SCRIPT_SRC_DIR} to ${SCRIPT_DST_DIR}")
add_custom_command(
    TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${SCRIPT_SRC_DIR} ${SCRIPT_DST_DIR}
    COMMENT "Copying Scripts directory to build output directory..."
)
# -----------------

# ---- Install ----
if(RAYX_INSTALL)
    if(APPLE OR UNIX)
        install(TARGETS ${PROJECT_NAME}
            RUNTIME DESTINATION bin
            LIBRARY DESTINATION lib
            ARCHIVE DESTINATION lib
        )
    elseif(WIN32)
        install(TARGETS ${PROJECT_NAME}
            RUNTIME DESTINATION .
            LIBRARY DESTINATION .
            ARCHIVE DESTINATION .
        )
    endif()
    install(DIRECTORY ${RAYX_SOURCE_DIR}/Data/nff
            DESTINATION ${INSTALL_DATA_DIR}/Data)
    install(DIRECTORY ${RAYX_SOURCE_DIR}/Scripts
            DESTINATION ${INSTALL_DATA_DIR})
endif()
# -----------------
