# TradingSystem progress

## Current work

- **Phase 3 complete.** Tasks 34–41 completed, including Task 41 final validation and stress testing.
- **Next.** Review the candidate before publishing `v0.3.0`, then begin Phase 4 quantitative strategies when directed.
- **Roadmap.** Phase 3.5 was cancelled. CSV/JSON exports support independent analysis.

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

- Task 39.3 added bounded batches, trusted inspection, and a synchronous post-commit event sink. A sink error propagates with the event counted and the simulator still running. The 27-trader demo reproduced identical results across two 10,000-event runs. The instrumentation audit informed the Task 40 native journal.

- Task 40 added trusted native journaling, sampled market and trader data, private signals and diagnostics, and CSV/JSON exports with a separate developer schema. The recorder demo exported 11,958 requests and 4,802 executions over 10,000 events.

- Task 41 added independent CSV ledger checks, per-event financial and order book invariant checks, a fresh-build CI matrix, and a reproducible performance benchmark. Default snapshot intervals are now 10/100/100 at depth 5. Marked PnL uses integer cash change before floating-point marking.

## Latest verified tests

2026-12-02 in WSL2, using GCC 13.3.0, CMake 3.28.3, CPython 3.12.3,
and pybind11 3.1.0. Local configurations used warnings-as-errors.

| Configuration | Verified results |
|---|---|
| Debug, Python disabled | 8 CTest suites, 131 C++ cases |
| Release, Python disabled | 8 CTest suites, 131 C++ cases |
| Release, Python enabled | 9 CTest suites (8 native plus the binding integration suite), 144 Python cases total |
| Debug, Python enabled, clean source copy | 9 CTest suites (8 native plus bindings), 144 Python cases total |
| Debug, combined ASan/UBSan, Python disabled | All 8 native suites and 131 cases passed outside the sandbox with leak detection enabled |

Python count includes 9 binding tests, 17 fundamental tests, 10 Agent
tests, 24 NoiseTrader tests, 13 InformedTrader tests, 20 LiquidityProvider
tests, 35 simulator tests, 12 recorder tests, and 4 phase integration tests.
The in-sandbox sanitizer run failed because LeakSanitizer cannot run under the
sandbox tracer. All eight suites also passed in the sandbox with
`ASAN_OPTIONS=detect_leaks=0`. The clean-source verification copied tracked
and candidate source files to a fresh directory without existing build or
environment artifacts. Python 3.10 is covered by the CI configuration and was
unavailable for local execution. The hosted workflow has not run locally.

## Benchmark and release notes

See [benchmarks/README.md](benchmarks/README.md) for the exact measurements and commands. All four snapshot intervals and the selected-trader run produced the same exact order and trade CSVs on the seeded 10,000-event workload. Capturing three portfolios instead of thirty at interval 1 reduced peak RSS from 273.1 MiB to 81.8 MiB. The million-event headless and sparse recorded runs matched final state and finished in 214.47 s and 327.29 s. The recorded run peaked at 1,082.8 MiB RSS and exported 152.20 MiB in 5.88 s.

The release audit found no tracked build outputs, environments, or generated
datasets. A targeted scan found no common credential signatures in source.
All 19 native stub classes and their members matched the compiled extension.
Documentation now avoids machine-specific repository paths and declares the
Python version requirement consistently.

Before publishing `v0.3.0`, review the uncommitted release candidate, verify
the hosted CI matrix, and confirm release metadata. Phase 4
begins with quantitative strategy work. The validation establishes a research
baseline and does not certify production use.

## v0.3.0 release preparation

- Linux and WSL2 are the initial targets. The fresh install was verified on Ubuntu 24.04 under WSL2 x86-64 with GCC 13.3.0, CMake 3.28.3, and CPython 3.12.3. macOS, native Windows, and bare-metal Linux were outside this verification run. Native MSVC lacks the required `__int128` feature. Hosted Linux CI is configured for Python 3.10 and 3.12.
- A clean temporary source copy with spaces in its path used a newly created virtual environment and installed `requirements-build.txt` from PyPI. CMake discovered pybind11 3.1.0 through the environment's Python and used the raw package path to handle spaces. A native Debug build with bindings disabled and a Python-enabled Release build both passed their CTest suites with warnings-as-errors. All 131 native cases and 144 Python tests passed.
- The exchange demo and both 10,000-event simulator modes ran successfully. Research and restricted CSV/JSON exports were verified. The headless and recorded reports matched, and the recorded run reproduced 11,958 requests and 4,802 executions. All 19 native stub classes matched the new extension. The custom-agent example also ran from outside the source directory using explicit import paths.
- The current tracked tree had no generated datasets, native binaries, virtual environments, or matches for common credential signatures. The original developer path appeared in earlier versions of `AGENTS.md`. Git history also retains a non-no-reply commit identity email. Review that metadata before public distribution. Hosted CI and publication remain pending.
- The maintainer selected the [MIT License](LICENSE) for v0.3.0. The root license carries the copyright notice for Samyajyoti Biswas (2026) and is included in the portable source copy.

## Python 3.10 CI seed validation

- The first hosted run on Python 3.10.22 passed dependency installation, configuration, compilation, and CTest. The full unittest log and the local reproduction both showed four failures in Agent, InformedTrader, LiquidityProvider, and NoiseTrader. Python 3.10 accepted unsupported hashable seeds with a deprecation warning.
- Added one shared seed validator for the base Agent, built-in strategies, fundamental models, and simulator registrations. Unsupported types now raise the existing component-specific exception before RNG initialization. The root simulator seed still requires a non-boolean integer, and the scheduler and signal RNGs still receive SHA-256-derived integers. Bytearray seeds are converted to equivalent bytes when creating an RNG because the Python 3.10 build rejected raw bytearrays.
- Fresh Release builds passed all 131 C++ cases across eight suites and all 147 Python tests on both CPython 3.10.22 and 3.12.3. The Python runs treated deprecation warnings as errors. The 10,000-event seeded demo produced byte-identical output before and after the fix on 3.10. The standalone fundamental suite also passed without the extension on the import path.
