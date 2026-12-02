# TradingSystem project context

See [AGENTS.md](AGENTS.md) for standing instructions. See [PROGRESS.md](PROGRESS.md) for the latest verification, active blockers, and next steps.

## Current implementation and layout

| Path | Purpose |
|---|---|
| `include/`, `src/` | C++ exchange, risk, order management, matching, limit order book, portfolio, market data, and gateway |
| `bindings/trading_core.cpp` | pybind11 public API |
| `typings/trading_core.pyi`, `.vscode/settings.json` | Static binding types and WSL workspace import paths |
| `python/demo.py` | Python exchange example |
| `python/simulator/fundamental.py` | Implemented fundamental value models |
| `python/agents/` | Base Agent, NoiseTrader, InformedTrader, and LiquidityProvider, exported from `agents` |
| `tests/` | C++ regressions, Python bindings integration, fundamental model tests, and agent tests |
| `CMakeLists.txt`, `README.md` | Build and test configuration and usage |

A trusted Python host registers traders and creates gateways. Agents submit actions through their gateways, which call the C++ exchange and return execution reports and trader-scoped state. Public market snapshots expose aggregated price levels. The planned simulator will own scheduling, fundamental value evolution, and information distribution. The planned trusted recorder will collect market and trader data.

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
| 39 | Market Simulator and Scheduler | Next |
| 40 | Market Recorder | Pending |
| 41 | Integration Tests | Pending |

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

## Planned future work

### Task 39 — Market Simulator and Scheduler

Coordinate:

- Simulation clock.
- Fundamental value evolution.
- Agent scheduling.
- Trader registration.
- Gateway creation.
- Information distribution.
- Reproducible seeded simulations.

Before scheduling an informed trader, the trusted simulator computes its private estimate `S(i,t) = F(t) + epsilon(i,t)`. Draw independent Gaussian noise with mean zero and standard deviation from `get_signal_noise()` using the simulator's seeded RNG. Call `receive_signal(S, exchange_timestamp)` before `on_step(exchange_timestamp)`. Keep the true value and fundamental model in the trusted simulator. The agent uses its own RNG only for order sizing.

Register each LiquidityProvider and pass its matching trader-specific gateway. Schedule `on_step(exchange_timestamp)` in a reproducible order, with each activation running to completion before the next agent acts. The provider uses public market data and its own exchange snapshots, so the simulator supplies no private estimate.

Floating-point fundamental-model time must be mapped consistently to integer exchange timestamps. The exact timestamp unit has not been finalized.

### Task 40 — Recorder

Record market data, fundamental value, portfolio state, exposure, PnL and other simulation metrics.

The recorder is a trusted simulation component, not a source of privileged information for trading agents.

### Task 41 — Integration tests

Verify reproducibility, accounting conservation, risk constraints, market consistency and agent information boundaries.

### Later phases

Phase 4: Trading strategies, including momentum, EWMA, mean reversion, inventory-aware market making, order book imbalance and eventually more advanced strategies.

Phase 5: Analytics, strategy comparison, PnL attribution, risk metrics, visualization and backtesting.

Phase 6: Performance optimization, profiling, memory layout, latency, throughput and HFT-related systems engineering.

Avoid premature optimization.

## Limitations and open decisions

- Exchange time uses integer timestamps and fundamental-model time uses floating-point increments. The simulator's timestamp unit and conversion policy are still open.
- The gateway provides API-level isolation for trusted agents. The simulator must pair each registered ID with its matching gateway because the gateway exposes no bound trader ID.
- Task 39, Market Simulator and Scheduler, is next. The recorder and simulation integration tests are planned.
- See [PROGRESS.md](PROGRESS.md#latest-verified-tests) for the dated verification baseline and reproduction commands.
