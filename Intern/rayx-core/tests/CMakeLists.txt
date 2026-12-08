# The test binary builds rayx-core's own sources together with the tests, with the library's flags. The shared library
# hides everything but its api, and most tests need the internals: the kernel functions, the lowering, the materials.
file(GLOB_RECURSE TEST_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(rayx-core-tests ${SOURCE} ${TEST_SOURCE})
# source properties are per directory, so the cuda language has to be set again here. the tests run kernels too.
alpaka_source(${ALPAKA_SOURCE} ${TEST_SOURCE})
rayx_core_setup_target(rayx-core-tests)
target_include_directories(rayx-core-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(rayx-core-tests PRIVATE gtest)
# the RAY-UI beamlines and exports of the Reference tests, read from the source tree
target_compile_definitions(rayx-core-tests PRIVATE RAYX_TEST_REFERENCE_INPUT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/reference/input")
# the library copies Data/ next to the binaries, where the tests find the material tables
add_dependencies(rayx-core-tests rayx-core)

# one ctest entry per layer, see README.md. coverage profiles go to the build directory, not to wherever ctest runs.
set(RAYX_TEST_LAYERS Component Invariant Pipeline Analytic Validation Reference)
foreach(layer ${RAYX_TEST_LAYERS})
    add_test(NAME rayx-core-${layer} COMMAND rayx-core-tests --gtest_filter=${layer}_*)
    set_tests_properties(rayx-core-${layer} PROPERTIES
        LABELS ${layer}
        ENVIRONMENT "LLVM_PROFILE_FILE=${CMAKE_BINARY_DIR}/coverage/%p.profraw")
endforeach()
# the validation layer does not exist yet; its tests are the specification for it
set_tests_properties(rayx-core-Validation PROPERTIES DISABLED TRUE)
