# TradingSystem

A single-asset exchange simulator with order matching, risk checks, portfolio
accounting, market snapshots, and trader-specific gateways.

## Install from source

Linux and WSL2 are the initial targets. The verified release environment is
Ubuntu 24.04 on WSL2 x86-64 with GCC 13.3, CMake 3.28, and CPython 3.12.
Hosted Linux CI is configured for Python 3.10 and 3.12.

- **Native exchange:** CMake 3.20 or newer, a build tool such as Make or
  Ninja, and a C++20 compiler with `__int128` support on the target. The
  risk engine uses this compiler extension for intermediate arithmetic.
- **Optional Python bindings and simulator:** Python 3.10 or newer with
  matching development headers and virtual environment support.
  `requirements-build.txt` pins the binding build dependency. The Python
  simulator and recorder otherwise use the standard library.
- **Optional editor tools:** VS Code and Pylance can use the workspace-relative
  settings and type stubs. Any editor or terminal can drive the build.

macOS is unverified. Recent Apple Clang is a candidate on targets that provide
both the required C++20 features and `__int128`. Native Windows with MSVC is
outside the support target because the risk engine requires `__int128`.
Windows users can build inside WSL2. Alternative native Windows toolchains
remain unverified.

On Ubuntu or WSL2 Ubuntu, the native prerequisites are
`git build-essential cmake`. Add `python3 python3-dev python3-venv` for the
Python build and make sure the interpreter is at least Python 3.10.

Set `REPOSITORY_URL` to the Git URL supplied by the maintainer or use a source
archive. Run the remaining commands from the directory with `CMakeLists.txt`.

```sh
git clone "$REPOSITORY_URL" TradingSystem
cd TradingSystem
```

### Build and test the native exchange

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug -DTRADING_BUILD_PYTHON=OFF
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

Create a local environment and install the declared dependency into it.
CMake queries the selected interpreter for its installed pybind11 CMake
package. To override that discovery with another installation, pass
`-Dpybind11_DIR="/path/to/pybind11/cmake"` explicitly.

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements-build.txt

cmake -S . -B build/python -DCMAKE_BUILD_TYPE=Release \
  -DTRADING_BUILD_PYTHON=ON \
  -DPython_EXECUTABLE="$(command -v python)"
cmake --build build/python --parallel
ctest --test-dir build/python --output-on-failure

export PYTHONPATH="$PWD/python:$PWD/build/python"
python -m unittest discover -s tests
python python/demo.py
```

Use a fresh build directory when changing Python interpreters or compilers.
The compiled extension belongs to the interpreter and platform used to
build it. Keep shell path expansions quoted when the checkout path contains
spaces.

With Python enabled, CTest runs the C++ suites and the Python integration
suite using the configured interpreter. The default C++ build requires
neither Python nor pybind11.

The trusted host constructs an `Exchange`, registers traders, and passes each
agent only its assigned `TradingGateway` from `exchange.create_gateway(trader_id)`.
The gateway keeps the Exchange alive and returns independent, read-only
snapshots and sanitized fills. Missing order and market values appear as
`None`. This is API-level isolation for trusted Python code.

## Run a headless market simulation

With the virtual environment active and `PYTHONPATH` set as above, run from
the repository root. The demo uses a mean-reverting fundamental model
and 27 traders with a fixed seed.

```sh
python python/simulate_market.py --events 10000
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

See [PROJECT_CONTEXT.md](PROJECT_CONTEXT.md) for the full API, recorder audit, and
project roadmap.

## Market Data and Event Recorder

The optional recorder uses the standard library. Phase 3.5 was cancelled.
Use the CSV and JSON exports with external tools such as Python, Pandas,
NumPy, or Jupyter.

Run the recorded simulation after building the bindings and setting
`PYTHONPATH` as above:

```sh
experiment=$(mktemp -d "${TMPDIR:-/tmp}/TradingSystem experiment.XXXXXX")
python python/simulate_market.py --events 10000 --record-dir "$experiment"
```

The demo writes `research/` and `trader_1/` under the experiment directory.
It reads the restricted execution CSV and prints the trader's gross VWAP.

### Public API

```python
RecorderConfig(
    enabled: bool = True,
    datasets: frozenset[str] = <all datasets below>,
    market_interval: int = 10,
    portfolio_interval: int = 100,
    orderbook_interval: int = 100,
    depth: int = 5,
    portfolio_trader_ids: tuple[int, ...] | None = None,
)
MarketRecorder(config: RecorderConfig | None = None, *,
               metadata: Mapping[str, Any] | None = None)
attach(simulator: MarketSimulator) -> None
finalize() -> None
detach() -> None
get_dataset(name: str, *, trader_id: int | None = None) -> list[dict[str, Any]]
export_research(directory: str | Path) -> None
export_trader(directory: str | Path, trader_id: int) -> None
```

Import `MarketRecorder` and `RecorderConfig` from `simulator`. Attach during
setup and before sending any setup requests you intend to record. Run any
number of batches, then finalize or detach. Detaching also finalizes.
Exporting an attached recorder captures a checkpoint before writing.
Exports require a new or empty directory. A recorder is single-use.

`get_dataset` is trusted research access and returns copies. Use the optional
trader filter with orders, trades, portfolios, activations, diagnostics, or
private signals. Filtered research trades still contain counterparty fields.
Use `export_trader` for developer delivery.

A custom strategy subclasses `Agent`, implements `on_step(timestamp: int)`,
and uses its assigned gateway through inherited methods. Keep strategy
randomness in `self._rng`. For example, this minimal agent observes and
records the spread whenever it is available:

```python
from agents import Agent

class SpreadObserver(Agent):
    def on_step(self, timestamp: int) -> None:
        spread = self.get_market_snapshot(timestamp, depth=1).spread
        if spread is not None:
            self.record_diagnostic("spread", spread)
```

Register it before `sim.start()` with
`sim.add_agent(1, SpreadObserver, 100_000)`. For a custom constructor,
accept the trader ID, gateway, and optional `seed`, call the base
constructor, and supply other parameters through `agent_kwargs`.

Custom agents can call `Agent.record_diagnostic(name: str, value: float) -> None`
from `on_step`. Names must be nonempty strings and values must be finite real
numbers excluding booleans. Repeated names append in call order. Valid calls
outside activation or with diagnostics disabled produce no row. The interface
provides no read access to recorded data.

### Datasets and units

Prices are exchange ticks, quantities are integer units, timestamps are integer
exchange ticks, and elapsed time is in model units. CSV fields that are missing
are blank. Native enums use uppercase names such as `BUY`, `CANCELLED`, and
`NONE`. Enabled empty datasets still have headers.

| Dataset | Columns |
|---|---|
| `market` | event_index, timestamp, time, best_bid, best_ask, midpoint, spread, last_trade_price, best_bid_quantity, best_ask_quantity, bid_depth_quantity, ask_depth_quantity, imbalance |
| `trades` | trade_id, event_index, request_index, phase, timestamp, sequence, price, quantity, buyer_id, seller_id, buy_order_id, sell_order_id, aggressor_side |
| `orders` | event_index, request_index, phase, timestamp, trader_id, order_id, action, side, order_type, requested_price, requested_quantity, success, filled_quantity, remaining_quantity, cancelled_quantity, status, exchange_reject_reason, risk_reject_reason, best_bid_before, best_ask_before, midpoint_before |
| `portfolios` | event_index, timestamp, trader_id, initial_cash, cash, position, average_entry_price, realized_pnl, unrealized_pnl, total_pnl, equity, mark_price, reserved_cash, outstanding_buy_quantity, outstanding_sell_quantity, active_order_count |
| `orderbook` | event_index, timestamp, side, price, quantity |
| `activations` | event_index, timestamp, time, trader_id, agent_type |
| `diagnostics` | event_index, timestamp, trader_id, observation_index, name, value |
| `private_signals` | event_index, timestamp, trader_id, signal |
| `fundamental` | event_index, timestamp, time, fundamental_value |

Orders and trades are exact records in native request and match order. Use the
one-based request index with the event index. The phase is `activation`,
`failed_activation`, or `outside_activation` for setup and other external
requests linked to the current tick. Cancellation has no native request
timestamp and receives the simulator tick. A request interrupted by an
unexpected native exception can have a blank outcome. The order status on
a submission describes its immediate outcome. Join native trades by either
order ID to recover subsequent passive fills. Quote context is captured just
before a submission. Request-side pricing fields describe submissions, and
cancellation quantity describes the amount cancelled.

Market, portfolio, and Level 2 snapshots sample independently at their
configured intervals and include event zero and explicit final checkpoints.
Repeated captures at the same event replace that snapshot. A checkpoint
taken mid-run remains recorded if execution continues. An empty Level 2
snapshot has no level rows. Fundamental and activation data are recorded
per completed event when enabled. Failed activations can retain native
requests, delivered signals, and diagnostic observations without producing a
completed activation row.

Portfolios use the public midpoint, then the last trade price. Without either
price, non-flat positions have unavailable equity and marked PnL. A flat
position still has known cash equity and zero unrealized PnL. Unrealized PnL
is `(mark - average_entry_price) * position`, equity is
`cash + mark * position`, and total PnL is `(cash - initial_cash) + mark * position`. Subtracting cash
balances before floating-point marking preserves small PnL changes on large
balances.
For an explicitly fundamental-marked research analysis, join the research
fundamental history by event index and label the resulting measure.

### Choose a snapshot cadence

| Use case | Market / portfolio / order book interval | Depth and selection |
|---|---|---|
| Debug a short run | 1 / 1 / 1 | Depth 5 or deeper if needed. Select the traders being debugged. |
| Ordinary research | 10 / 100 / 100 (defaults) | Depth 5. Record all portfolios or select the traders under study. |
| Large experiments | 100–1,000 / 1,000 / 1,000 | Use shallow depth, select portfolios, and omit unneeded datasets. Retain orders and trades for exact execution analysis. |

Intervals are independent. Start and finalization capture checkpoints even
off the sampling grid. Trades and order requests are exact whenever enabled.
Sampling does not change the simulation or consume RNG draws.

Sampled equity can miss the actual peak or trough and understate maximum
drawdown measured on the same mark convention. Sampled positions and exposure
can miss intra-interval peaks, including exposure that rises and falls within
one activation. Exact orders and fills can reconstruct inventory changes
between samples, while reconstructing marked risk also needs suitable prices.
Short-horizon markouts have coarser timing and can miss the requested horizon.
Report the sampling cadence and mark-selection rule, and use denser market
sampling for short-horizon work. Even interval 1 observes post-activation
snapshots, so it cannot recover every intermediate book state.

See [benchmark measurements](benchmarks/README.md) for the WSL timing and memory
baseline and reproducible commands. The repository's GitHub Actions workflow
covers native Debug, Release, and combined ASan/UBSan builds, plus Python
bindings and tests on Python 3.10 and 3.12.

### Exports, failure behavior, and analysis

Research exports contain all enabled datasets and reproducibility metadata.
The recorder knows the simulation and agent seeds, initial cash, risk limits,
agent types, weights, and model type. Supply model and strategy parameters,
version information, and any dependencies of custom factories as JSON-safe
`metadata`. Arbitrary Python factories are reconstructed by the caller.

Restricted exports contain public market and Level 2 data, public trade ID,
event, timestamp, price, quantity and aggressor side, and the chosen trader's
own orders, portfolio, diagnostics and signals. `executions.csv` joins to the
public tape by trade ID and supplies only that trader's buy or sell order ID.
Competitor identifiers, rejected foreign cancellation targets, activation
history, true fundamental values, and research metadata are excluded. The
filtering is intended for trusted Python code and does not create a sandbox.

The native journal is disabled by default and makes no Python callbacks.
Recorder errors propagate and detach capture. If the error occurred after
the activation completed, the event remains counted and the simulator can
continue. The research summary identifies a recording error or failed event.
Rows already retained remain available. An export I/O failure can leave a
partial destination, so use a fresh directory when retrying.

For independent analysis, use portfolio snapshots for marked PnL and position
distributions. Compute order fill rates from executed quantity joined to
requested quantity, separating rejected requests and reporting trade-side
volume only once. Compute VWAP as total price-times-quantity over execution
quantity. For slippage, compare executions with the recorded pre-submit
midpoint or executable quote when available and sign by the trade side. A
restricted fill's own order ID can be joined to its own submission context.
For markouts and adverse selection, compare the signed fill price with the
next available public mark at a fixed event or time horizon. Record snapshot
cadence and the missing-mark policy alongside results. Sparse snapshots
approximate the requested horizon.

Memory grows with enabled exact records and sampled observations. Native
buffering grows with the number of requests and fills between drains. The
Python recorder retains rows in memory until released, and dataset getters
copy rows on request. Use dataset selection, longer snapshot intervals,
smaller depth, and fewer recorded portfolios for larger simulations.

## License

TradingSystem is available under the [MIT License](LICENSE).
