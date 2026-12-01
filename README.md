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

## Python bindings

The Python extension is optional. From the project directory in WSL, use a
Linux Python 3.9 or later with its development headers and venv support. On
Ubuntu, the required tools are available as `build-essential`, `cmake`,
`python3-dev`, and `python3-venv`.

```sh
python3 -m venv .venv
source .venv/bin/activate
python -m pip install pybind11

cmake -S . -B build/python -DCMAKE_BUILD_TYPE=Debug \
  -DTRADING_BUILD_PYTHON=ON \
  -DPython_EXECUTABLE="$VIRTUAL_ENV/bin/python" \
  -Dpybind11_DIR="$(python -m pybind11 --cmakedir)"
cmake --build build/python --parallel
ctest --test-dir build/python --output-on-failure

export PYTHONPATH="$PWD/build/python"
python -c 'import trading_core; print(trading_core.__file__)'
python python/demo.py
```

With Python enabled, CTest runs the C++ suites and the Python integration
suite using the configured interpreter. The default C++ build requires
neither Python nor pybind11.

The trusted host constructs an `Exchange`, registers traders, and passes each
agent only its assigned `TradingGateway` from `exchange.create_gateway(trader_id)`.
The gateway keeps the Exchange alive and returns independent, read-only
snapshots and sanitized fills. Missing order and market values appear as
`None`. This is API-level isolation for trusted Python code.
