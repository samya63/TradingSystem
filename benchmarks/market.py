"""Measure a seeded mixed market. Run each invocation in a fresh Linux/WSL process."""

import argparse
import hashlib
import json
import resource
from pathlib import Path
from time import perf_counter

from agents import InformedTrader, LiquidityProvider, NoiseTrader
from simulator import MarketRecorder, MarketSimulator, MeanReverting, RecorderConfig, SimulatorConfig


DATASETS = frozenset({"orders", "trades", "market", "portfolios", "orderbook"})


def build_market(traders):
    sim = MarketSimulator(
        SimulatorConfig(seed=42, time_step=0.1),
        lambda seed: MeanReverting(100, long_term_mean=100, volatility=0.5, seed=seed),
    )
    for trader_id in range(1, traders + 1):
        slot = (trader_id - 1) % 10
        agent_type = NoiseTrader if slot < 7 else InformedTrader if slot == 7 else LiquidityProvider
        sim.add_agent(trader_id, agent_type, 100_000)
    return sim


def state_digest(sim):
    market = sim.get_market_snapshot()
    portfolios = [sim.get_portfolio(trader) for trader in sim.trader_ids]
    assert sum(row.position for row in portfolios) == 0
    assert sum(row.cash - row.initial_cash for row in portfolios) == 0
    assert market.best_bid is None or market.best_ask is None or market.best_bid < market.best_ask
    state = (
        sim.timestamp, sim.fundamental_value, market.last_trade_price,
        [(row.price, row.quantity) for row in market.bids],
        [(row.price, row.quantity) for row in market.asks],
        [(row.cash, row.position, row.average_entry_price, row.realized_pnl) for row in portfolios],
        [[(item.order.id, item.order.price, item.order.remaining_quantity, item.order.side.name)
          for item in sim.get_active_orders(trader)] for trader in sim.trader_ids],
    )
    return hashlib.sha256(json.dumps(state).encode()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--traders", type=int, required=True)
    parser.add_argument("--events", type=int, required=True)
    parser.add_argument("--interval", type=int, help="use this interval for all sampled datasets")
    parser.add_argument("--portfolio-traders", type=int, help="record portfolios for the first N IDs")
    parser.add_argument("--record", type=Path, help="enable recording and export here")
    parser.add_argument("--count-only", action="store_true",
                        help="count native requests/trades in bounded batches, without retaining records")
    args = parser.parse_args()
    if args.traders < 1 or args.events < 1:
        parser.error("trader and event counts must be positive")
    if args.record is not None and args.count_only:
        parser.error("choose retained recording or count-only capture")
    if args.portfolio_traders is not None and not 0 <= args.portfolio_traders <= args.traders:
        parser.error("--portfolio-traders must be between zero and the trader count")

    sim = build_market(args.traders)
    recorder = None
    intervals = {} if args.interval is None else dict(
        market_interval=args.interval, portfolio_interval=args.interval, orderbook_interval=args.interval
    )
    selection = (None if args.portfolio_traders is None
                 else tuple(range(1, args.portfolio_traders + 1)))
    config = RecorderConfig(datasets=DATASETS, portfolio_trader_ids=selection, **intervals)
    if args.record is not None:
        recorder = MarketRecorder(config)
        recorder.attach(sim)
    if args.count_only:
        sim._exchange.set_request_recording(True)

    start = perf_counter()
    sim.start()
    requests = executions = None
    if args.count_only:
        requests = executions = 0
        while sim.event_count < args.events:
            sim.run(min(2048, args.events - sim.event_count))
            batch = sim._exchange.drain_recorded_requests()
            requests += len(batch)
            executions += sum(len(request.trades) for request in batch)
    else:
        sim.run(args.events)
    if recorder is not None:
        recorder.detach()
    elapsed = perf_counter() - start
    peak_run = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    digest = state_digest(sim)

    export_seconds = files = rows = None
    if recorder is not None:
        start = perf_counter()
        recorder.export_research(args.record)
        export_seconds = perf_counter() - start
        files = {file.name: file.stat().st_size for file in sorted(args.record.iterdir())}
        rows = json.loads((args.record / "summary.json").read_text())["rows"]
        requests, executions = rows["orders"], rows["trades"]

    print(json.dumps(dict(
        traders=args.traders, events=args.events, seed=42,
        mode="recorded" if recorder else "count-only" if args.count_only else "headless",
        intervals=[config.market_interval, config.portfolio_interval, config.orderbook_interval]
        if recorder else None,
        depth=config.depth if recorder else None, portfolio_traders=args.portfolio_traders,
        seconds=elapsed, events_per_second=args.events / elapsed,
        requests=requests, executions=executions,
        executions_per_second=None if executions is None else executions / elapsed,
        peak_run_kib=peak_run, peak_total_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
        export_seconds=export_seconds, file_bytes=files, rows=rows, state_sha256=digest,
    ), sort_keys=True))


if __name__ == "__main__":
    main()
