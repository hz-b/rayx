# Testing

rayx's tests are one binary, `rayx-lib-tests`, built with `-DRAYX_BUILD_RAYX_TESTS=ON`:

```bash
ctest --test-dir build          # every layer
ctest --test-dir build -L Analytic  # one layer
build/bin/release/rayx-lib-tests --gtest_filter=Pipeline_*
```

[The tests' README](https://github.com/hz-b/rayx/blob/master/Intern/rayx-lib/tests/README.md) describes the principles
the tests follow and the layers they are organized in, from single components to comparisons with RAY-UI.
