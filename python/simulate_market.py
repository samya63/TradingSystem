"""Run a reproducible mixed-agent market experiment in WSL."""

import argparse
import csv
from collections import Counter
from pathlib import Path

from agents import InformedTrader, LiquidityProvider, NoiseTrader
from simulator import (
    MarketRecorder, MarketSimulator, MeanReverting, RecorderConfig, SimulationEvent, SimulatorConfig,
)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--events", type=int, default=10_000)
    parser.add_argument("--record-dir", type=Path, help="write research and trader-1 exports")
    args = parser.parse_args()
    if args.events < 0:
        parser.error("--events must be non-negative")

    model_params = dict(initial_value=100, long_term_mean=100, reversion_speed=0.1,
                        volatility=0.5)
    simulator = MarketSimulator(
        SimulatorConfig(seed=42, time_step=0.1),
        lambda seed: MeanReverting(seed=seed, **model_params),
    )
    recorder = None
    if args.record_dir is not None:
        recorder = MarketRecorder(
            RecorderConfig(market_interval=25, portfolio_interval=100,
                           orderbook_interval=50, depth=5),
            metadata={"model_parameters": model_params,
                      "strategy_parameters": "Constructor defaults for all agents"},
        )
        recorder.attach(simulator)

    trader_id = 1
    for agent_type, count in ((NoiseTrader, 20), (InformedTrader, 3), (LiquidityProvider, 4)):
        for _ in range(count):
            simulator.add_agent(trader_id, agent_type, 100_000)
            trader_id += 1

    activations: Counter[int] = Counter()

    def count_activation(event: SimulationEvent) -> None:
        activations[event.trader_id] += 1

    simulator.set_event_sink(count_activation)
    simulator.start()
    simulator.run(args.events)

    market = simulator.get_market_snapshot()
    print(f"Completed events: {simulator.event_count:,}")
    print(f"Final fundamental value: {simulator.fundamental_value:.4f}")
    for name, value in (("Best bid", market.best_bid), ("Best ask", market.best_ask),
                        ("Mid-price", market.mid_price), ("Spread", market.spread)):
        print(f"{name}: {value if value is not None else 'unavailable'}")

    mark = simulator.fundamental_value
    print(f"Common evaluation mark (final fundamental value): {mark:.4f}")
    print(f"{'Trader':>6}  {'Strategy':<18} {'Activations':>11}  {'Position':>8}"
          f"  {'Cash':>11}  {'Realized PnL':>13}  {'Marked PnL':>12}")
    aggregate_position = 0
    aggregate_cash = 0
    aggregate_realized = 0.0
    for info in simulator.get_trader_info():
        portfolio = simulator.get_portfolio(info.trader_id)
        cash_change = portfolio.cash - portfolio.initial_cash
        marked_pnl = cash_change + portfolio.position * mark
        aggregate_position += portfolio.position
        aggregate_cash += cash_change
        aggregate_realized += portfolio.realized_pnl
        print(f"{info.trader_id:>6}  {info.agent_type:<18} {activations[info.trader_id]:>11}"
              f"  {portfolio.position:>8}  {portfolio.cash:>11,}"
              f"  {portfolio.realized_pnl:>13.2f}  {marked_pnl:>12.2f}")
    print(f"Aggregate position: {aggregate_position}")
    print(f"Aggregate cash change: {aggregate_cash:,}")
    print(f"Aggregate realized PnL: {aggregate_realized:.2f}")
    print(f"Aggregate marked PnL: {aggregate_cash + aggregate_position * mark:.2f}")

    if recorder is not None:
        recorder.detach()
        trades = recorder.get_dataset("trades")
        print(f"Recorded executions: {len(trades):,}")
        print(f"Recorded requests: {len(recorder.get_dataset('orders')):,}")
        print(f"Recorded trade quantity: {sum(row['quantity'] for row in trades):,}")
        research = args.record_dir / "research"
        developer = args.record_dir / "trader_1"
        recorder.export_research(research)
        recorder.export_trader(developer, 1)
        with (developer / "executions.csv").open(newline="", encoding="utf-8") as file:
            rows = list(csv.DictReader(file))
        volume = sum(int(row["quantity"]) for row in rows)
        if volume:
            vwap = sum(int(row["price"]) * int(row["quantity"]) for row in rows) / volume
            print(f"Trader 1 CSV readback: {len(rows)} executions, gross VWAP {vwap:.4f}")
        else:
            print("Trader 1 CSV readback: no executions")
        print(f"Research export: {research}")
        print(f"Developer export: {developer}")


if __name__ == "__main__":
    main()
