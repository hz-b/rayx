# Debugging

rayx is a library, so it is debugged through a program that uses it: one of your own, or the test binary
`rayx-lib-tests`, built with `-DRAYX_BUILD_RAYX_TESTS=ON` and `-DCMAKE_BUILD_TYPE=Debug`.

With gdb:

```bash
gdb --args build/bin/debug/rayx-lib-tests --gtest_filter=Analytic_Foil*
```

In VS Code, a launch configuration ([more here](https://code.visualstudio.com/Docs/editor/debugging)) with

- `"program": "${workspaceFolder}/build/bin/debug/rayx-lib-tests"`
- `"args": ["--gtest_filter=<suite>*"]`, to run only the tests of interest

A Debug build also checks rayx's internal assertions (`RAYX_DETAIL_DEBUG_MODE`), and the test binary's
`--rayx-verbose` turns on rayx's verbose log.
