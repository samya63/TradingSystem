# TradingSystem progress

## Current work

- **Phase 3, Task 39 — Market Simulator and Scheduler.** Next task, awaiting the owner's instruction.
- **Completed.** Phase 1 (`v0.1.0`), Phase 2 (`v0.2.0`), Task 34 (fundamental models), Task 35 (base Agent), Task 36 (NoiseTrader), Task 37 (InformedTrader), and Task 38 (LiquidityProvider).
- **Pending.** Tasks 39–41 cover the simulator and scheduler, recorder, and simulation integration tests.

## Recent decisions and checkout findings

- Task 34 gives each fundamental model an independent RNG and resets the value, clock, and random sequence. The mean-reverting step bounds `reversion_speed * dt` to `(0, 1]`.
- Task 35 delegates trading and state queries to the gateway. The simulator will supply each agent's registered ID and matching gateway.
- On 2026-12-02, found seven pre-existing empty untracked placeholders under `python/agents/`, `python/simulator/`, `python/strategies/`, and `tests/test_simulator.py`. The owner subsequently implemented NoiseTrader in that checkout.
- On 2026-12-02, configured VS Code at the TradingSystem root to resolve Python sources and the WSL extension. Generated `typings/trading_core.pyi` from the compiled API and checked all 17 public types against it. The workspace runtime paths loaded the extension and an Agent subclass exercised inherited order and snapshot methods. The Python integration (9) and Agent (10) tests passed again. Live editor completions remain unverified.

- Task 36.3 computes the candidate using the existing anchor and offset rules, then enforces positive prices and a one-tick separation from the opposite quote. A buy at an ask of 1 is skipped. Three focused tests reproduced the pricing and submission bugs before the fix.

- Task 36.4 implemented random cancellation of one own active order. Task 36.5 sorts the active order IDs before drawing from the inherited RNG, validates constructor inputs and copied action weights, and exports `NoiseTrader` from `agents`.

- Task 37 added InformedTrader with one-use private signals, strict executable-price thresholds, and market orders capped at best-level liquidity. Task 39 owns seeded Gaussian signal generation and delivery before each informed trader's scheduled step.

- Task 38 added LiquidityProvider. It cancels existing orders, prices from fresh public data, skews quotes using current inventory, and sizes both sides using outstanding exposure. It stops replacement after a failed cancellation and otherwise attempts valid quotes bid first, ask second.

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
| **Total** | **224** |

```bash
PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=python:build/python .venv/bin/python -m unittest discover -s tests
regression_dir=$(mktemp -d /tmp/tradingsystem-task38-XXXXXX)
cmake -S . -B "$regression_dir" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$regression_dir" --parallel 4
ctest --test-dir "$regression_dir" --output-on-failure -V
```

The existing `build/debug/DartConfiguration.tcl` stores the uppercase Windows-mount path as `BuildDirectory`. Both spellings resolve to the same directory, but a write probe through the cached spelling returned a read-only filesystem error under the current sandbox. The lowercase workspace path accepted the probe. The fresh build under `/tmp` let CTest write its logs and run all suites.

## Blockers, limitations, and next steps

- No blocker for Task 39. Await the owner's direction on the simulator and scheduler.
- InformedTrader holds one pending estimate, uses best-level liquidity only, and leaves risk and accounting to the exchange. Seeded replay requires identical signal deliveries, market inputs, and scheduling.
- LiquidityProvider uses a full cancel-and-replace refresh and linear inventory skew. Inventory risk and adverse selection can outweigh captured spread. Task 39 should schedule it synchronously using its own gateway and public observations.
- In Task 39, generate each informed trader's signal using the trusted simulator's seeded RNG, then deliver it with the exact exchange timestamp before the agent's step. The simulator timestamp unit and conversion policy are still open.
