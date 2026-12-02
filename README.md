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

## Run a headless market simulation

From the TradingSystem root in WSL, use the existing virtual environment and
compiled Python extension. The demo uses a mean-reverting fundamental model
and 27 traders with a fixed seed.

```sh
PYTHONPATH=python:build/python .venv/bin/python python/simulate_market.py --events 10000
PYTHONPATH=python:build/python .venv/bin/python -m unittest discover -s tests
```

The demo prints activation counts, final quotes, positions, cash, realized PnL,
and total marked PnL. Each trader's total marked PnL is
`cash - initial_cash + position * common_mark`. The demo uses the final
fundamental value as the common evaluation mark. A missing quote is displayed
as unavailable.

### Drive the simulator from Python

```python
from agents import LiquidityProvider
from simulator import MarketSimulator, RandomWalk, SimulatorConfig

sim = MarketSimulator(SimulatorConfig(seed=42, time_step=0.1),
                      lambda seed: RandomWalk(100, seed=seed))
sim.add_agent(1, LiquidityProvider, 100_000, activation_weight=1.0)
sim.start()
event = sim.step()
sim.run(100)
market = sim.get_market_snapshot(depth=5)
portfolio = sim.get_portfolio(1)
```

Run bounded batches to control when execution pauses. Recreate the simulator
with the same configuration, model factory, and agent registrations to
restart an experiment. The scheduler and signal streams are seeded
independently. Exchange timestamps are integer event ticks starting at 1.
Elapsed model time is the tick multiplied by the configured time step.

Use `set_event_sink(callback)` for trusted post-event observation and
`set_event_sink(None)` to detach it. `run()` keeps no event history. If a
callback raises, execution returns the exception with that event already
counted. Resume with a later call after resolving the sink error. Market and
trader inspections return snapshots. The gateway-backed market inspection
requires at least one registered trader.

See [PROJECT_CONTEXT.md](PROJECT_CONTEXT.md) for the full API, recorder audit,
and research-platform roadmap.
