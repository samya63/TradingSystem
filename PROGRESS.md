# TradingSystem progress

## Current work

- **Phase 3, Task 40 — Market Data and Event Recorder.** Next task, awaiting the owner's instruction.
- **Completed.** Phase 1 (`v0.1.0`), Phase 2 (`v0.2.0`), Task 34 (fundamental models), Task 35 (base Agent), Task 36 (NoiseTrader), Task 37 (InformedTrader), Task 38 (LiquidityProvider), Task 39.1 (simulator initialization), Task 39.2 (event execution, scheduling, clock, and private signals), and Task 39.3 (batch execution and trusted inspection).
- **Pending.** Task 40 recorder, Task 41 simulation integration tests, and the Phase 3.5 research platform.

## Recent decisions and checkout findings

- Task 34 gives each fundamental model an independent RNG and resets the value, clock, and random sequence. The mean-reverting step bounds `reversion_speed * dt` to `(0, 1]`.
- Task 35 delegates trading and state queries to the gateway. The simulator will supply each agent's registered ID and matching gateway.
- On 2026-12-02, found seven pre-existing empty untracked placeholders under `python/agents/`, `python/simulator/`, `python/strategies/`, and `tests/test_simulator.py`. The owner subsequently implemented NoiseTrader in that checkout.
- On 2026-12-02, configured VS Code at the TradingSystem root to resolve Python sources and the WSL extension. Generated `typings/trading_core.pyi` from the compiled API and checked all 17 public types against it. The workspace runtime paths loaded the extension and an Agent subclass exercised inherited order and snapshot methods. The Python integration (9) and Agent (10) tests passed again. Live editor completions remain unverified.

- Task 36.3 computes the candidate using the existing anchor and offset rules, then enforces positive prices and a one-tick separation from the opposite quote. A buy at an ask of 1 is skipped. Three focused tests reproduced the pricing and submission bugs before the fix.

- Task 36.4 implemented random cancellation of one own active order. Task 36.5 sorts the active order IDs before drawing from the inherited RNG, validates constructor inputs and copied action weights, and exports `NoiseTrader` from `agents`.

- Task 37 added InformedTrader with one-use private signals, strict executable-price thresholds, and market orders capped at best-level liquidity. Task 39 owns seeded Gaussian signal generation and delivery before each informed trader's scheduled step.

- Task 38 added LiquidityProvider. It cancels existing orders, prices from fresh public data, skews quotes using current inventory, and sizes both sides using outstanding exposure. It stops replacement after a failed cancellation and otherwise attempts valid quotes bid first, ask second.

- Task 39.1 added typed setup, trader-specific agent registration, independent SHA-256-derived RNG streams, and read-only lifecycle and clock state. A failure after native registration begins invalidates setup because the exchange cannot remove a trader.

- Task 39.2 added one weighted activation per event in stable trader-ID order, integer event timestamps with elapsed time computed from the configured step, and per-trader Gaussian signal delivery. Unexpected execution errors leave the simulator failed and preserve any partial mutations.

- Task 39.3 added bounded batches, trusted inspection, and a synchronous post-commit event sink. A sink error propagates with the event counted and the simulator still running. The 27-trader demo reproduced identical results across two 10,000-event runs. The Task 40 instrumentation audit and finalized Phase 3.5 roadmap are in `PROJECT_CONTEXT.md`.

## Latest verified tests

2026-12-02 in WSL. Python used the existing Python 3.12.3 virtual environment and compiled extension. C++ tests used a fresh Debug build.

| Suite | Passed |
|---|---:|
| C++ regressions | 131 cases across 8 CTest suites |
| Python integration | 9 |
| Fundamental models | 17 |
| Base Agent | 10 |
| NoiseTrader | 24 |
| InformedTrader | 13 |
| LiquidityProvider | 20 |
| Simulator initialization | 13 |
| Simulator execution | 16 |
| Simulator batch execution and trusted inspection | 6 |
| **Total** | **259** |

```bash
PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=python:build/python .venv/bin/python -m unittest discover -s tests
regression_dir=$(mktemp -d /tmp/tradingsystem-task393-XXXXXX)
cmake -S . -B "$regression_dir" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$regression_dir" --parallel 4
ctest --test-dir "$regression_dir" --output-on-failure -V
```

The existing `build/debug/DartConfiguration.tcl` stores the uppercase Windows-mount path as `BuildDirectory`. Both spellings resolve to the same directory, but a write probe through the cached spelling returned a read-only filesystem error under the current sandbox. The lowercase workspace path accepted the probe. The fresh build under `/tmp` let CTest write its logs and run all suites.

## Blockers, limitations, and next steps

- No blocker for Task 39 completion. Task 40 is next and requires a trusted capture interface for full trades and request outcomes.
- The completed-event sink can collect post-activation snapshots. Event-exact fills, cancellations, order transitions, and private signals require instrumentation at their source.
- Use bounded batches for interactive execution. Restart with a fresh simulator and the same configuration and registrations. Saved configuration formats, capture storage, and the dashboard remain future work.
