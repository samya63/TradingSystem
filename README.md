# TradingSystem

A single-asset exchange simulator with order matching, risk checks, portfolio
accounting, market snapshots, and trader-specific gateways.

## Build and test

Use CMake 3.20 or later and a C++20 compiler with `__int128` support, such as
GCC or Clang on Linux or WSL. Run these commands from the directory containing
`CMakeLists.txt`.

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel
ctest --test-dir build/debug --output-on-failure
```

For Release, use `build/release` and `-DCMAKE_BUILD_TYPE=Release`. Test
assertions are enabled in both builds. With a multi-config generator, use
`--config Debug` or `--config Release` when building and the matching
`ctest -C Debug` or `ctest -C Release` when testing.

Pass `-DTRADING_WARNINGS_AS_ERRORS=ON` at configure time to make warnings
fail the build. On a GCC or Clang toolchain with the sanitizer runtimes, enable
AddressSanitizer and UndefinedBehaviorSanitizer separately or together.

```sh
cmake -S . -B build/sanitized -DCMAKE_BUILD_TYPE=Debug \
  -DTRADING_ENABLE_ASAN=ON -DTRADING_ENABLE_UBSAN=ON
cmake --build build/sanitized --parallel
ctest --test-dir build/sanitized --output-on-failure
```

The `trading_core` static library is built with position-independent code
and is linked by all eight CTest suites. To build only the library, configure
with `-DBUILD_TESTING=OFF`.
