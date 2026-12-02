# Phase 3 performance baseline

Measured on WSL2 Linux 6.6.87.2 x86-64 on an Intel Core Ultra 7 256V with eight
logical CPUs exposed and 7.6 GiB of RAM available to WSL. The runner used
CPython 3.12.3, GCC 13.3.0, CMake 3.28.3, pybind11 3.1.0, and the Release
extension. These are single-run wall-clock measurements from fresh Python
processes. Small workloads are sensitive to timing noise. The simulator runs
on one thread. The measurements are a research baseline, without a latency or
capacity guarantee.

From the repository root, build the Python extension as described in the
[main README](../README.md#python-bindings) with `-DCMAKE_BUILD_TYPE=Release`.
Use a new output directory per invocation:

```sh
export PYTHONPATH=python:build/python
.venv/bin/python benchmarks/market.py --traders 100 --events 100000
benchmark_root=$(mktemp -d /tmp/tradingsystem-benchmark-XXXXXX)
for interval in 1 10 100 1000; do
    .venv/bin/python benchmarks/market.py --traders 30 --events 10000 \
      --interval "$interval" --record "$benchmark_root/interval_$interval"
done
.venv/bin/python benchmarks/market.py --traders 30 --events 10000 \
  --interval 1 --portfolio-traders 3 --record "$benchmark_root/selected"
```

The runner uses seed 42, a mean-reverting fundamental, equal activation
weights, and a 70% noise / 10% informed / 20% liquidity-provision mix.
Recorded runs retain exact orders and trades and sample market, portfolio,
and Level 2 snapshots at depth 5. Activation, diagnostics, private signals,
and fundamental histories are disabled in the benchmark. Timing starts
after construction and registration and ends after final capture. Export is
timed separately. RSS is the Linux process high-water mark at the end of the
simulation. Export bytes cover all CSV and JSON files. The JSON output also
includes per-file sizes, row counts, peak RSS through export, and a digest of
the final market, portfolios, and active orders.

## Snapshot frequency

All six 30-trader runs below completed 10,000 events with **13,370 order
requests and 4,479 executions** each. The order and trade CSVs were
byte-identical across all sampling configurations. Every final-state digest
matched the headless run.

| Market / portfolio / depth interval | Recorded portfolios | Runtime (s) | Events/s | Executions/s | Peak RSS (MiB) | Export (s) | Export (MiB) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 / 1 / 1 | 30 | 2.27 | 4,403 | 1,972 | 273.1 | 1.33 | 35.34 |
| 10 / 10 / 10 | 30 | 0.45 | 22,342 | 10,007 | 57.0 | 0.15 | 4.80 |
| 100 / 100 / 100 | 30 | 0.32 | 31,610 | 14,158 | 35.2 | 0.06 | 1.75 |
| 1,000 / 1,000 / 1,000 | 30 | 0.40 | 24,931 | 11,167 | 33.2 | 0.06 | 1.45 |
| 1 / 1 / 1, selected traders | 3 | 0.70 | 14,320 | 6,414 | 81.8 | 0.26 | 7.53 |
| 10 / 100 / 100 (new defaults) | 30 | 0.42 | 23,630 | 10,584 | 36.0 | 0.08 | 1.81 |

With interval 1, selecting three portfolios instead of thirty reduced peak
RSS by approximately 70% and portfolio rows from 300,030 to 30,003.
The default preserves market marks every 10 events at a similar memory cost
to uniform interval 100. Selecting fewer traders and sampling every 1,000
events are useful when exact requests and trades dominate the retained data.
See the [sampling guidance](../README.md#choose-a-snapshot-cadence) for the
precision cost to drawdown, peak exposure, and markouts.

## Stress workloads

Headless throughput excludes capture. The request and execution counts for
paired rows come from the equivalent recorded run. Counts are reused in the
headless executions/s calculation once the final-state digests match.

| Traders | Events | Mode | Runtime (s) | Events/s | Requests | Executions | Executions/s | Peak RSS (MiB) | Export (s) | Export (MiB) |
|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 10 | 1,000 | Headless | 0.008 | 127,967 | 1,363 | 421 | 53,874 | 21.9 | — | — |
| 10 | 1,000 | Default recording | 0.037 | 26,762 | 1,363 | 421 | 11,267 | 23.2 | 0.005 | 0.16 |
| 30 | 10,000 | Headless | 0.086 | 116,255 | 13,370 | 4,479 | 52,071 | 22.9 | — | — |
| 30 | 10,000 | Default recording | 0.423 | 23,630 | 13,370 | 4,479 | 10,584 | 36.0 | 0.080 | 1.81 |
| 100 | 100,000 | Headless | 3.180 | 31,450 | 134,102 | 45,329 | 14,256 | 35.9 | — | — |
| 100 | 100,000 | Default recording | 8.586 | 11,647 | 134,102 | 45,329 | 5,280 | 220.5 | 0.931 | 26.86 |
| 100 | 1,000,000 | Headless | 214.472 | 4,663 | 1,394,127 | 248,240 | 1,157 | 143.3 | — | — |
| 100 | 1,000,000 | Sparse recording, 10 portfolios | 327.293 | 3,055 | 1,394,127 | 248,240 | 758 | 1,082.8 | 5.882 | 152.20 |

On the 100,000-event workload, default capture took 2.70× the headless run
time before export. Exact journaling remains proportional to order and fill
activity even when snapshot intervals are increased. An independent read of
the 100,000-event CSV exports matched 45,329 unique trades against both
counterparties, 97,011 unique submissions, and all 100 final portfolios.

The million-event recording used 1,000 / 1,000 / 1,000 intervals, the first
ten portfolios, and a 1.5 GiB virtual-memory limit. It took 1.53× the headless
time before export. The export comprised 134.09 MiB of orders, 16.61 MiB of
trades, and 1.50 MiB of sampled datasets and metadata. Peak RSS through export
was 1,087.9 MiB. A separate native count-only run drained the journal every
2,048 events, took 284.644 s and peaked at 148.3 MiB RSS. It matched the
retained request and execution counts. All three runs had the same final-state
digest. An independent read of the million-event export verified all 248,240
trade IDs and both counterparties against 970,567 unique submissions, then
reconciled integer cash and position changes with the ten final recorded
portfolios. Dense million-event sampling was outside the benchmark budget.

```sh
.venv/bin/python benchmarks/market.py --traders 100 --events 1000000
.venv/bin/python benchmarks/market.py --traders 100 --events 1000000 --count-only
(
  ulimit -v 1572864
  timeout 600 .venv/bin/python benchmarks/market.py --traders 100 --events 1000000 \
    --interval 1000 --portfolio-traders 10 --record "$benchmark_root/million"
)
```
