# TradingSystem project instructions

Read this file, [PROJECT_CONTEXT.md](PROJECT_CONTEXT.md), and [PROGRESS.md](PROGRESS.md) before beginning work. Check the current branch, working tree, and affected code against the handoff. Use this file for standing instructions, the context file for architecture, APIs, and specifications, and the progress log for task status and verification. Update the progress log whenever a task is completed or an important architectural decision is made. Keep all three files synchronized when major changes affect their respective content.

## Goals and architecture

Build an electronic exchange from scratch to learn exchange infrastructure, market microstructure, market making, and quantitative strategies. Use it as a realistic, reproducible simulator for developing and comparing trading bots and for competitions with a friend. Prioritize correctness, modularity, and realistic market behavior. Defer performance optimization until profiling justifies it.

The C++ exchange is synchronous, single-threaded, and single-asset, with integer prices, quantities, and timestamps and price-time priority. Python owns strategies, simulation scheduling, and fundamental value models. The exchange owns validation, execution, outstanding risk exposure, orders, and portfolio state. Give each trusted Python agent only its own trader-specific gateway and the strategy inputs it is authorized to receive. Keep the true fundamental value within trusted simulation components and provide informed strategies only their private signals. Preserve these boundaries and use seeded RNGs where reproducibility matters.

## Environment and commands

Work from the repository directory containing `CMakeLists.txt` in WSL or Linux. Use Python 3.10+, CMake 3.20+, and a C++20 GCC or Clang toolchain with `__int128` support. Use a local virtual environment and install the optional binding build dependency from `requirements-build.txt`. `trading_core` is this repository's pybind11 extension, built into `build/python`.

```bash
python3 -m venv .venv  # only when an environment does not already exist
source .venv/bin/activate
python -m pip install -r requirements-build.txt
export PYTHONPATH="$PWD/python:$PWD/build/python${PYTHONPATH:+:$PYTHONPATH}"

cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel
ctest --test-dir build/debug --output-on-failure

cmake -S . -B build/python -DCMAKE_BUILD_TYPE=Debug \
  -DTRADING_BUILD_PYTHON=ON \
  -DPython_EXECUTABLE="$(command -v python)"
cmake --build build/python --parallel
python -c 'import trading_core; print(trading_core.__file__)'
python -m unittest discover -s tests
```

VS Code workspace settings live in `.vscode/settings.json` at the TradingSystem root. They point Pylance at `python/`, `build/python/`, and `typings/`. Update `typings/trading_core.pyi` when the public pybind11 API changes.

See [README.md](README.md) for sanitizer and Release configurations. With bindings enabled, CTest includes the Python integration suite. Run unittest discovery for the complete Python suite.

## Collaboration, implementation, and review

- The owner implements NoiseTrader, InformedTrader, LiquidityProvider, and trading strategies. The owner and Codex collaborate on fundamental models and the simulator. Codex handles the base Agent, recorder, comprehensive tests, repetitive infrastructure, and boilerplate when delegated.
- Implement owner-assigned work only on explicit request. For a problem statement, provide the specification, interfaces, mathematical models, relevant APIs, and acceptance criteria. Show small usage examples for unfamiliar APIs.
- In reviews, identify bugs and explain their impact before rewriting code. Follow existing conventions, including typed Python interfaces, snake_case Python APIs, and C++ headers in `include/` with implementations in `src/`. Preserve existing architectural decisions, discuss changes before adopting them, and avoid unrelated refactoring.
- Run relevant tests when verifying changes. Report the commands and observed results, and disclose assumptions, limitations, and blockers. Call a test passed only when it was executed successfully.
- Preserve the owner's uncommitted work and untracked files. Commit, merge, or tag only when explicitly requested.
