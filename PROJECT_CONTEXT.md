# TradingSystem project context

See [AGENTS.md](AGENTS.md) for standing instructions. See [PROGRESS.md](PROGRESS.md) for the latest verification, active blockers, and next steps.

## Current implementation and layout

| Path | Purpose |
|---|---|
| `include/`, `src/` | C++ exchange, risk, order management, matching, limit order book, portfolio, market data, and gateway |
| `bindings/trading_core.cpp` | pybind11 public API |
| `typings/trading_core.pyi`, `.vscode/settings.json` | Static binding types and WSL workspace import paths |
| `python/demo.py`, `python/simulate_market.py` | Python exchange example and standalone mixed-agent simulation |
| `python/simulator/fundamental.py` | Implemented fundamental value models |
| `python/simulator/simulator.py` | Headless simulator setup, weighted scheduling, clock, and private signal delivery |
| `python/simulator/recorder.py` | Exact request and execution data, sampled observations, and filtered exports |
| `python/agents/` | Base Agent, NoiseTrader, InformedTrader, and LiquidityProvider, exported from `agents` |
| `tests/` | C++ regressions, Python bindings integration, fundamental model tests, and agent tests |
| `CMakeLists.txt`, `README.md` | Build and test configuration and usage |

A trusted Python host registers traders and creates gateways. Agents submit actions through their gateways, which call the C++ exchange and return execution reports and trader-scoped state. Public market snapshots expose aggregated price levels. The simulator owns setup, registration, weighted scheduling, fundamental advancement, and signal delivery. The optional trusted recorder captures native executions, order requests, and sampled market and trader state.

## Completed phases

### Phase 1 — C++ exchange

Completed and tagged `v0.1.0`.

Commit: `3515cb9`.

Implemented:

- Common trading types and enums.
- Order and Trade structures.
- Limit order book.
- Price-time priority matching engine.
- Portfolio accounting.
- Order Management System.
- Risk Manager.
- Exchange orchestration.
- Public market data snapshots.
- Trader-specific TradingGateway.
- CMake build infrastructure.
- Comprehensive regression tests.

Important design decisions:

- Prices and quantities use integer representations.
- Orders and trades use integer timestamps.
- Market orders execute immediately and cancel any unfilled remainder.
- Limit orders can rest in the order book.
- Trades execute at resting order prices.
- Risk management accounts for outstanding order exposure.
- Portfolio and order state are maintained authoritatively by the exchange.
- Public market data exposes aggregated price levels, not individual traders' private orders.

### Phase 2 — Python integration

Completed and tagged `v0.2.0`.

Commit: `eaeca79`.

Implemented the `trading_core` Python extension using pybind11.

Relevant files:

- `bindings/trading_core.cpp`
- `python/demo.py`
- `tests/test_python_integration.py`
- `CMakeLists.txt`

The Python API exposes restricted trader-specific gateways rather than unrestricted exchange access to trading agents.

Example:

```python
import trading_core as tc

exchange = tc.Exchange(tc.RiskLimits(), 100)
exchange.register_trader(1, 100000)
gateway = exchange.create_gateway(1)
```

Gateway API:

- `submit_limit_order(side, price, quantity, timestamp)`
- `submit_market_order(side, quantity, timestamp)`
- `cancel_order(order_id)`
- `get_order(order_id)`
- `get_active_orders()`
- `get_portfolio()`
- `get_exposure()`
- `get_market_snapshot(timestamp, depth)`

Verify actual bindings before relying on additional implementation details.

## Phase 3 — Market Simulation

Current phase.

| Task | Component | Status |
|---|---|---|
| 34 | Fundamental Value Models | Complete |
| 35 | Base Agent Interface | Complete |
| 36 | Noise Trader | Complete |
| 37 | Informed Trader | Complete |
| 38 | Liquidity Provider | Complete |
| 39 | Market Simulator and Scheduler | Complete |
| 40 | Market Data and Event Recorder | Complete |
| 41 | Final integration, validation, and stress testing | Complete |

### Task 34 — Fundamental Value Models

Implemented in `python/simulator/fundamental.py`.

Classes:

- `FundamentalModel`
- `RandomWalk`
- `GeometricBrownianMotion`
- `MeanReverting`

Arithmetic random walk:

\[
F_{t+\Delta t}=\max(F_{\min},F_t+\mu\Delta t+\sigma\sqrt{\Delta t}Z)
\]

Geometric Brownian motion:

\[
F_{t+\Delta t}=F_t\exp((\mu-\sigma^2/2)\Delta t+\sigma\sqrt{\Delta t}Z)
\]

Mean-reverting process:

\[
F_{t+\Delta t}=\max(F_{\min},F_t+\theta(m-F_t)\Delta t+\sigma\sqrt{\Delta t}Z)
\]

Each model maintains an independent RNG, current fundamental value and elapsed floating-point simulation time.

Reset restores initial value, time and RNG state.

The fundamental model is independent of the exchange.

### Task 35 — Base Agent Interface

Implemented in `python/agents/agent.py`.

Exported from `python/agents/__init__.py`.

The base class is abstract and has the constructor:

`Agent(trader_id, gateway, seed=None)`

Inherited attributes:

- `_trader_id`
- `_gateway`
- `_rng`

Public API:

| Method | Return value |
|---|---|
| `get_trader_id()` | Trader ID |
| `get_market_snapshot(timestamp, depth=5)` | MarketSnapshot |
| `get_portfolio()` | PortfolioSnapshot |
| `get_exposure()` | ExposureSnapshot |
| `get_active_orders()` | List of OrderSnapshot |
| `get_order(order_id)` | OrderSnapshot or None |
| `submit_limit_order(side, price, quantity, timestamp)` | ExecutionReport |
| `submit_market_order(side, quantity, timestamp)` | ExecutionReport |
| `cancel_order(order_id)` | CancelResult |
| `cancel_all_orders()` | List of CancelResult |
| `on_step(timestamp)` | Abstract strategy method |

The simulator must supply a correctly associated trader ID and gateway because the gateway does not expose its bound trader ID.

Agents must not receive the Exchange object or duplicate authoritative portfolio and order state.

The information boundary is intended for trusted Python agents and is not a security sandbox.

The mean-reverting implementation uses an Euler–Maruyama step and requires `0 < reversion_speed * dt <= 1`. All models require finite positive `dt`. GBM raises on numerical overflow or underflow to zero. The models expose `step(dt=1.0)`, `get_value()`, `get_time()`, and `reset()`.

The binding requires explicit `depth` for `TradingGateway.get_market_snapshot`. The Agent wrapper defaults it to `5`. The gateway keeps its parent Exchange alive. Trusted host methods also include `has_trader(trader_id)`, `trader_count()`, `get_risk_limits()`, and `set_risk_limits(risk_limits)`.

## Completed task — Task 36: NoiseTrader

Implemented in `python/agents/noise_trader.py` and exported by `agents`. Task 36.3 finalized passive prices, Task 36.4 added cancellation, and Task 36.5 finalized validation, deterministic cancellation ordering, and regression coverage.

Constructor interface:

```python
NoiseTrader(
    trader_id,
    gateway,
    reference_price=100,
    min_quantity=1,
    max_quantity=10,
    max_price_offset=5,
    action_weights=None,
    seed=None
)
```

Inherit from `Agent`.

On every `on_step(timestamp)` invocation, select at most one trading action using the inherited RNG.

Default actions and weights:

| Action | Weight |
|---|---:|
| Market buy | 20 |
| Market sell | 20 |
| Limit buy | 20 |
| Limit sell | 20 |
| Cancel one own order | 10 |
| Idle | 10 |

Order quantities are uniformly sampled integers between the configured minimum and maximum.

Limit-order offsets are uniformly sampled integers between zero and `max_price_offset`.

Public price anchor priority:

1. Mid-price when both sides exist.
2. Last traded price.
3. Best bid.
4. Best ask.
5. Configured reference price.

Limit buy:

- If a best bid exists, use best bid minus the random offset.
- Otherwise, use floor of the price anchor minus the offset.
- Ensure the price is positive and strictly below the best ask if one exists.
- Do nothing if no valid positive passive price exists.

Limit sell:

- If a best ask exists, use best ask plus the random offset.
- Otherwise, use ceiling of the price anchor plus the offset.
- Ensure the price is positive and strictly above the best bid if one exists.

Cancellation:

- Retrieve own active orders.
- Sort the order IDs and select one uniformly using the inherited RNG. This makes the choice reproducible even if the gateway lists the same orders in a different order.
- Cancel using `snapshot.order.id`.
- Do nothing if there are no active orders.

Additional requirements:

- Trader IDs, reference prices, quantities, and offsets require integers and reject booleans. The reference price and minimum quantity are positive, the maximum quantity is at least the minimum, and the offset is non-negative. Agent validates gateway type and ID range. Seeds reject booleans and non-finite floats.
- Optional action weights must be an ordered, non-text sequence of exactly six real numbers. Boolean, negative, or non-finite weights are invalid. Their sum must be finite and positive. Each agent copies its weights.
- Use only the inherited RNG.
- Do not access the true fundamental value.
- Do not implement separate risk management or portfolio accounting.
- Do not retry rejected orders.

The strategy deliberately ignores profitability and inventory. Its purpose is to generate uninformed order flow. Seeded replay assumes identical market inputs and scheduling. Submitted prices and quantities must fit the binding's signed 64-bit integer types. The final Task 36 run passed 60 Python tests and 131 C++ regression cases. See [PROGRESS.md](PROGRESS.md#latest-verified-tests) for reproduction commands and the CTest path investigation.

## Important Agent API details

MarketSnapshot fields:

- `best_bid`
- `best_ask`
- `mid_price`
- `spread`
- `last_trade_price`
- `imbalance`
- `timestamp`
- `bids`
- `asks`

Missing market information may be represented by `None`.

Each price level contains `price` and `quantity`.

PortfolioSnapshot fields:

- `initial_cash`
- `cash`
- `position`
- `average_entry_price`
- `realized_pnl`

ExposureSnapshot fields:

- `outstanding_buy_quantity`
- `outstanding_sell_quantity`
- `reserved_cash`
- `active_order_count`

ExecutionReport fields:

- `order_id`
- `accepted`
- `status`
- `filled_quantity`
- `remaining_quantity`
- `reject_reason`
- `risk_reject_reason`
- `fills`

An accepted order is not necessarily filled.

OrderSnapshot contains an `order` object, so access the order ID using `snapshot.order.id`.

Order sides are `tc.Side.BUY` and `tc.Side.SELL`.

Market snapshots are current observations, not historical queries.

Portfolio and order snapshots do not update automatically. Retrieve fresh snapshots when necessary.

## Completed task — Task 37: InformedTrader

`InformedTrader(trader_id, gateway, signal_noise=2.0, min_edge=2.0, min_quantity=1, max_quantity=10, seed=None)` inherits from `Agent` and is exported from `agents`. Noise and edge are finite non-negative reals. Quantities are positive integers in ascending order. Numeric parameters reject booleans.

- `get_signal_noise() -> float` returns the standard deviation configured for this agent.
- `receive_signal(signal: float, timestamp: int) -> None` accepts a finite estimate, including negative estimates, and an unsigned 64-bit timestamp. The latest delivery replaces the previous one. Older deliveries raise `ValueError` even after consumption. A new delivery for the same timestamp is allowed.
- `on_step(timestamp)` acts only when the pending signal matches the step timestamp exactly. It consumes that signal once, including for idle decisions and rejected orders.
- With a depth-one snapshot and private estimate `S`, buy when `S - best_ask > min_edge` or sell when `best_bid - S > min_edge`. Empty or missing sides provide no execution opportunity. The threshold uses executable prices.
- Draw the desired quantity uniformly from the inclusive configured bounds using the inherited RNG. Cap it at the quantity on the executable best level, even if this puts the order below `min_quantity`. Submit at most one positive market order per step. The synchronous exchange and immediate snapshot-to-submit path keep the order from sweeping deeper levels. Risk decisions and portfolio state stay with the exchange.

The agent holds one pending estimate. The simulator should schedule timestamps in order and deliver each estimate immediately before its corresponding step. The strategy does not model inventory or fees. Task 37 verification passed 73 Python tests and 131 C++ regression cases. See [PROGRESS.md](PROGRESS.md#latest-verified-tests) for commands and coverage.

## Completed task — Task 38: LiquidityProvider

`LiquidityProvider(trader_id, gateway, reference_price=100, half_spread=2.0, quote_quantity=10, inventory_limit=50, inventory_sensitivity=0.1, seed=None)` inherits from `Agent` and is exported from `agents`.

| Parameter | Meaning |
|---|---|
| `trader_id`, `gateway` | Registered trader and its matching gateway |
| `reference_price` | Positive integer fallback when the public book and trade history supply no price |
| `half_spread` | Positive finite distance from the reservation price before rounding and passive constraints |
| `quote_quantity` | Positive integer target size per side |
| `inventory_limit` | Positive integer strategy-level position bound |
| `inventory_sensitivity` | Finite non-negative price adjustment per inventory unit |
| `seed` | Standard Agent seed. The current quote policy is deterministic and makes no random draws |

Every step cancels the trader's existing active orders. Any failed cancellation stops replacement for that activation. After successful cancellations, it reads fresh market, portfolio, and exposure snapshots. It uses the first available public price in this order: mid-price, last trade, best bid, best ask, configured reference. This keeps stale own quotes out of the valuation snapshot.

With fair value `F_hat`, signed position `Q`, inventory sensitivity `gamma`, and half-spread `h`, the reservation price is `r = F_hat - gamma * Q`. The candidate bid is `floor(r - h)` and candidate ask is `ceil(r + h)`. A long position lowers the reservation price, a short position raises it, and zero sensitivity gives fixed-spread candidates before constraints.

Prices use positive integer ticks. The bid stays below the current best ask and the ask stays above the current best bid. The ask also stays above the proposed bid, including when both candidates hit the minimum tick. Quotes may improve the best price on their own side. An ask at tick 1 leaves no valid bid. Non-finite pricing skips replacement, and individual sides with prices or quantities outside the signed 64-bit gateway range are skipped.

The agent sizes bids as `max(0, min(q, L - Q - E_buy))` and asks as `max(0, min(q, L + Q - E_sell))`. Here `q` is target size, `L` is the inventory limit, and `E_buy` and `E_sell` are outstanding quantities. This suppresses further accumulation at the limit while permitting inventory-reducing orders. It submits at most one positive-sized bid and ask, in that order. One rejection leaves the other side eligible, and neither side is retried. The synchronous exchange and the precomputed one-tick separation keep the second submission passive.

This baseline uses linear inventory skew. A full Avellaneda–Stoikov model and selective refresh with queue-priority preservation remain future strategy work. Spread capture does not guarantee profitability because of inventory risk and adverse selection. Task 38 verification passed 93 Python tests and 131 C++ regression cases. See [PROGRESS.md](PROGRESS.md#latest-verified-tests) for commands.

## Completed task — Task 39.1: Simulator architecture and initialization

The trusted, headless `MarketSimulator` owns one exchange, one fresh fundamental model, and registrations containing each agent, its gateway, activation weight, and private-signal RNG. Clock and event count begin at zero. The exchange handles matching, orders, risk, accounting, and market data. The simulator supplies factories only the trader ID, its gateway, the chosen agent seed, and explicitly supplied strategy arguments. Factories and their arguments must be trusted. This boundary gives logical separation in Python and provides no security sandbox.

Public API exported from `simulator`:

- `SimulatorConfig(initial_reference_price: int = 100, risk_limits: tc.RiskLimits = <fresh instance>, seed: int = 0, time_step: float = 1.0)`. The reference price must fit the positive signed 64-bit range, the seed is an integer, and the time step is finite and positive. The frozen config holds a mutable native limits object. The exchange validates its fields and copies them at construction.
- `MarketSimulator(config: SimulatorConfig, fundamental_factory: Callable[[int], FundamentalModel])`. The trusted factory receives one positional seed and must return a fresh model at time zero, using that seed for reproducible evolution.
- `add_agent(trader_id: int, agent_factory: Callable[..., Agent], initial_cash: int, *, agent_kwargs: Mapping[str, Any] | None = None, seed: _Seed = None, activation_weight: float = 1.0) -> Agent`. The factory accepts `(trader_id, gateway, seed=..., **agent_kwargs)` and returns an Agent that retains the supplied ID and gateway. Initial cash is non-negative signed 64-bit, trader IDs are unsigned 64-bit, and weights are finite and positive.
- `start() -> None` requires at least one registered agent, seals registration, and transitions `SimulatorState.SETUP` to `RUNNING`. It advances neither the clock nor the fundamental model.
- Read-only properties `state: SimulatorState`, `time: float`, `timestamp: int`, `event_count: int`, `trader_ids: tuple[int, ...]` in registration order, `agent_count: int`, and trusted `fundamental_value: float`.

Invalid requests detected before native registration leave setup usable. Native trader registration exposes no rollback, and factories can fail after receiving a live gateway. A failure at or after the native registration attempt propagates the original error and sets `SimulatorState.FAILED`. The trusted caller must discard that simulator and rebuild. Metadata exposes only completed registrations.

Scheduler, fundamental, agent, and per-trader signal seeds derive independently from SHA-256 over ASCII `tradingsystem:v1:<hex simulator seed>:<stream>:<decimal trader ID or empty>`, interpreted as an unsigned big-endian integer. Unspecified agent seeds are derived by trader ID, independent of registration order. An explicit agent seed changes only that agent's stream. Fundamental-only named imports still work without the native extension.

```python
from agents import NoiseTrader
from simulator import MarketSimulator, RandomWalk, SimulatorConfig

simulator = MarketSimulator(SimulatorConfig(seed=42, time_step=0.25),
                            lambda seed: RandomWalk(100, seed=seed))
simulator.add_agent(1, NoiseTrader, 10_000, activation_weight=2.0)
simulator.start()
event = simulator.step()
```

Task 39.1 verification passed 106 Python tests and 131 C++ regression cases.

## Completed task — Task 39.2: Scheduler, clock, and private signals

`MarketSimulator.step() -> SimulationEvent` requires a running simulator. It advances the clock, calls the fundamental model once with the configured `time_step`, selects one agent, delivers a signal when applicable, runs that agent's entire `on_step(timestamp)`, then counts and returns the successful event. Activations are synchronous. An agent can carry out multiple exchange requests in one activation, and the exchange sequence number orders requests that share the event timestamp.

`SimulationEvent(event_index: int, timestamp: int, time: float, trader_id: int, agent_type: str, fundamental_value: float)` is a frozen dataclass exported from `simulator` for trusted callers. `agent_type` is the selected object's class name. The exchange timestamp is a one-based unsigned 64-bit event tick, with timestamp zero reserved for the initial state. Elapsed simulator time is `timestamp * time_step` in model units. Computing it from the integer timestamp avoids cumulative addition error in the simulator clock. The model still advances by `time_step` through its own API. Each activation uses the same timestamp for its signal, snapshots, and order submissions. The existing cancellation API takes only the order ID.

The scheduler uses ascending trader IDs independently of registration order. Each activation probability is the trader's weight divided by the total weight. The simulator converts the validated float weights to exact integer ratios, builds cumulative intervals at startup, and draws one uniform integer ticket from its dedicated seeded scheduler RNG. This avoids overflow in the weight sum and keeps every positive weight eligible.

`PrivateSignalReceiver` is an exported structural protocol with `get_signal_noise() -> float` and `receive_signal(signal: float, timestamp: int) -> None`. InformedTrader implements both. The simulator delivers `F(t) + sigma * Z` immediately before its activation, using that trader's seeded signal RNG. Zero noise delivers `F(t)` exactly and consumes no signal RNG draw. NoiseTrader and LiquidityProvider receive only their activation timestamp and use public observations through their gateways. The event summary and model stay with the trusted caller.

Starting with no agents, stepping before start or after failure, and recursive stepping raise `RuntimeError`. An empty start leaves setup available. Timestamp overflow, elapsed time that cannot advance as a finite float, and unexpected model, signal, gateway, or agent errors propagate and make the simulator terminally `FAILED`. Clock-range checks occur before event mutations. Later failures can leave the clock, model, or exchange advanced. The event count tracks completed events and the simulator performs no rollback. Exchange rejection reports are normal outcomes and the activation can complete.

The market starts empty unless the trusted caller explicitly submits orders through normal exchange APIs. The scheduler injects no liquidity or trades. Matching sets execution prices from the order book. Scheduling currently uses one weighted selection per fixed interval. Poisson arrivals remain future work.

Task 39.2 verification passed 122 Python tests and 131 C++ regression cases.

## Completed task — Task 39.3: Batch execution and trusted observation

The setup and step signatures above remain part of the public API. Task 39.3 adds:

| API | Behavior |
|---|---|
| `run(num_events: int) -> None` | Execute a bounded batch with the same semantics as repeated `step()`. Positive batches require `RUNNING`. Zero does nothing in any state. Negative integers raise `ValueError` and booleans or non-integers raise `TypeError`. |
| `set_event_sink(sink: Callable[[SimulationEvent], None] \| None) -> None` | Attach one trusted synchronous callback between events or detach with `None`. |
| `get_market_snapshot(depth: int = 5) -> tc.MarketSnapshot` | Read the current public book at the simulator timestamp through a registered gateway. Requires at least one registered trader. Depth zero omits book levels. |
| `get_trader_info() -> tuple[TraderInfo, ...]` | Read registration-order metadata. `TraderInfo(trader_id: int, agent_type: str, activation_weight: float)` is a frozen dataclass exported from `simulator`. |
| `get_portfolio(trader_id: int) -> tc.PortfolioSnapshot` | Read portfolio state for one registered trader. |
| `get_exposure(trader_id: int) -> tc.ExposureSnapshot` | Read outstanding exposure and cash reservations for one registered trader. |
| `get_active_orders(trader_id: int) -> tuple[tc.OrderSnapshot, ...]` | Read active orders in order-ID order. |

Trader lookups raise `KeyError` for a well-formed unregistered ID. Inspection uses stored gateways and returns snapshots through trusted APIs. Agent gateways retain their existing permissions.

The event sink runs once per successful event after bookkeeping and before the caller regains control. It can inspect committed snapshots. Callback errors propagate and stop the current batch, with the last event still counted and the simulator still `RUNNING`. There is no automatic redelivery or rollback. The caller can repair or detach the sink between events and resume with the remaining count. Reentrant execution and sink replacement during a callback are rejected. Actual event execution errors still make the simulator terminally `FAILED`. Callbacks are expected to be read-only. The simulator performs no observer-dependent RNG draws and keeps no event history.

Pause by stopping between single events or batches. Restart by constructing a fresh instance with the same configuration, model factory, and trader specifications, including parameters, cash, weights, and explicit seeds. Callers own experiment configuration and factory reconstruction, and control batch boundaries. Analysis callers can collect completed events from the sink and sample snapshots at a separate cadence. Synchronous sink work adds to execution time.

From the repository root in WSL:

```sh
PYTHONPATH=python:build/python .venv/bin/python python/simulate_market.py --events 10000
```

The demo uses simulation seed 42, initial fundamental value 100, 20 NoiseTraders, 3 InformedTraders, and 4 LiquidityProviders. It prints each trader's activations, cash, position, realized PnL, and total marked PnL. The common evaluation mark is the final fundamental value, and total marked PnL is `cash - initial_cash + position * mark`. Two 10,000-event runs produced identical output. The final fundamental was 98.4546, the book was 98 bid and 102 ask, the midpoint was 100, and the spread was 4. Aggregate position, cash change, and common-mark PnL were zero. Task 39.3 verification passed 128 Python tests and 131 C++ regression cases.

## Completed task — Task 40: Market Data and Event Recorder

`RecorderConfig` and `MarketRecorder` are exported from `simulator`. Use `attach(simulator)` during setup, before issuing orders to be recorded. `finalize()` flushes pending exact data and captures the current checkpoint. `detach()` finalizes and disables capture. The same recorder is single-use. `get_dataset(name, *, trader_id=None)` returns defensive copies for trusted research. `export_research(directory)` and `export_trader(directory, trader_id)` produce CSV datasets and JSON metadata. See [README.md](README.md#market-data-and-event-recorder) for the exact signatures, schemas, and marking conventions.

The native exchange instruments submit and cancel entry points when capture is enabled. It retains the request, pre-submit best prices, outcome, and canonical `Trade` for each processed execution. Python drains the trusted exchange journal around each activation and assigns the event and request indices. Setup and external operations are tagged `outside_activation`, and requests captured before an activation failure are tagged `failed_activation`. A native request interrupted before its outcome has a blank success field. Agents keep their existing gateway permissions and can provide optional write-only diagnostic values through `record_diagnostic(name, value)`. The simulator records private signals after delivery.

Sampling uses independent market, portfolio, and Level 2 intervals and a common depth. Start records event zero, and explicit finalization captures the final checkpoint, replacing samples at the same event index. Research exports include all enabled datasets and caller-supplied metadata. Restricted exports include public market and anonymized tape, plus the chosen trader's own orders, executions, portfolios, diagnostics, and signals. Both modes require a new or empty destination. Restricted exports omit fundamental and activation data, competitor identifiers, and research configuration. This is data filtering for trusted Python callers.

A recording failure detaches capture and propagates. The research summary marks the export incomplete via `recording_error`. Failure after a completed activation preserves the simulator's committed event count and permits later unrecorded execution. Execution errors retain the simulator's terminal failure behavior. Records are in memory, with a transient native buffer between drains. Exact requests and executions grow linearly with activity, while sampling frequency and depth control snapshot growth. No large-run throughput target is established.

The 10,000-event demonstration captured 11,958 requests, 4,802 executions, and 16,903 units of traded volume. Trader 1's restricted CSV contained 394 executions with a gross VWAP of 99.7212. The final book, portfolios, and common-mark PnL matched the headless demo. Task 40 verification passed 140 Python tests and 131 C++ regression cases across eight suites.

## Completed task — Task 41: Final validation

Phase 3 is a headless research simulator. The single-asset C++ exchange owns price-time matching, order state, risk, portfolio accounting, and market data. Python owns seeded scheduling, fundamental models, strategy decisions, recorder sampling, and filtered exports. The recorder's exact transaction tables and sampled observations are separate. Phase 4 focuses on quantitative trading strategies and consumes this interface.

Task 41 independently reconstructed cash, inventory, remaining quantities, and final order states from exported requests and fills. It checked conservation, uncrossed quotes, active quantity and reserved cash, risk limits, and aggregated book depth throughout representative mixed and single-strategy scenarios. The restricted CSV checks cross-reference trade IDs and verify that only the chosen trader's order IDs are present.

Recorder defaults are now market interval 10, portfolio interval 100, order book interval 100, depth 5. Each interval is configurable independently. Initial and final checkpoints remain unconditional, and exact capture does not sample requests or trades. [Benchmark results](benchmarks/README.md) document the observed effects of cadence and trader selection. [README.md](README.md#choose-a-snapshot-cadence) explains the impact on maximum drawdown, peak inventory exposure, and short-horizon markouts.

The recorder now computes marked PnL from integer cash change plus marked inventory to avoid losing small PnL changes when cash balances are large. Python 3.10 is the declared minimum for the simulator and bindings. Local validation used 3.12, and CI is configured for both 3.10 and 3.12. All 144 Python tests and 131 C++ cases passed. See [PROGRESS.md](PROGRESS.md) for build variants and [benchmarks/README.md](benchmarks/README.md) for measurements.

## Roadmap

### Phase 3.5 — Cancelled

The dashboard and associated frontend, web backend, live transport, database, and visualization infrastructure were cancelled. The project delivers structured research exports so bot developers can analyze their runs with external tools such as Python, Pandas, NumPy, and Jupyter. Those tools are optional consumers and are outside the simulator's dependencies.

### Later phases

Phase 4: Trading strategies, including momentum, EWMA, mean reversion, inventory-aware market making, order book imbalance and eventually more advanced strategies.

Phase 5: Analytics, strategy comparison, PnL attribution, risk metrics, and backtesting using external tools.

Phase 6: Performance optimization, profiling, memory layout, latency, throughput and HFT-related systems engineering.

Avoid premature optimization.

## Limitations and open decisions

- Event timestamps represent event ticks. Elapsed model time is expressed separately as floating-point time and can reach its representable limit before the exchange timestamp does.
- The gateway provides API-level isolation for trusted agents. The simulator must pair each registered ID with its matching gateway because the gateway exposes no bound trader ID.
- Phase 3 validation is complete. The recorder retains data in memory and samples aggregated Level 2 snapshots. Full historical exchange replay and production or low-latency validation are outside scope.
- See [PROGRESS.md](PROGRESS.md#latest-verified-tests) for the dated verification baseline and reproduction commands.

## v0.3.0 distribution targets

Linux and WSL2 are the initial source-build targets. The release candidate
was verified on Ubuntu 24.04 under WSL2 x86-64, including source, virtual
environment, build, and export paths containing spaces. Native builds
require CMake 3.20+ and a C++20 compiler with `__int128` support. Python
bindings are opt-in, require Python 3.10+ and its development headers, and
use the pinned pybind11 dependency in `requirements-build.txt`. CMake
queries the selected Python interpreter for the binding package and honors
an explicit `pybind11_DIR` override. The simulator and recorder use the
standard library. VS Code and Codex are optional development tools.

macOS and alternative native Windows toolchains remain unverified. Native
MSVC is outside the release target because of the exchange's compiler
extension requirement. See [README.md](README.md#install-from-source) for
installation commands and [PROGRESS.md](PROGRESS.md#v030-release-preparation)
for release verification and the Git history audit.

TradingSystem is licensed under the [MIT License](LICENSE), with copyright
(c) 2026 Samyajyoti Biswas. Include the root `LICENSE` file in portable
source distributions.
