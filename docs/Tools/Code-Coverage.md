# Code Coverage

Coverage is measured with Clang's source-based coverage (llvm-cov), for the test binary in a Debug build:

```bash
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Debug \
    -DRAYX_BUILD_RAYX_TESTS=ON -DRAYX_ENABLE_COVERAGE=ON
cmake --build build
ctest --test-dir build
```

ctest writes the profiles to `build/coverage/`. To merge them and see the coverage of rayx's sources:

```bash
llvm-profdata merge -o build/coverage/rayx.profdata build/coverage/*.profraw
llvm-cov report build/bin/debug/rayx-lib-tests -instr-profile=build/coverage/rayx.profdata Intern/rayx-lib/src
llvm-cov show build/bin/debug/rayx-lib-tests -instr-profile=build/coverage/rayx.profdata -format=html \
    -output-dir=build/coverage/html Intern/rayx-lib/src
```

`RAYX_ENABLE_COVERAGE` is off by default: an instrumented program writes a profile into the directory it runs in.
