"""Cross-check the native exchange against independent CSV ledger reconstruction."""

import csv
import json
import math
import tempfile
import unittest
from collections import Counter, defaultdict
from pathlib import Path

import trading_core as tc
from agents import Agent, InformedTrader, LiquidityProvider, NoiseTrader
from simulator import MarketRecorder, MarketSimulator, RandomWalk, RecorderConfig, SimulatorConfig


class PassiveAgent(Agent):
    def on_step(self, timestamp):
        pass


class Phase3IntegrationTests(unittest.TestCase):
    @staticmethod
    def read_csv(directory, name):
        with (directory / f"{name}.csv").open(newline="", encoding="utf-8") as file:
            return list(csv.DictReader(file))

    def simulation(self, limits=None, volatility=1):
        config = SimulatorConfig() if limits is None else SimulatorConfig(risk_limits=limits)
        return MarketSimulator(config, lambda seed: RandomWalk(100, volatility=volatility, seed=seed))

    def test_default_sampling_and_final_checkpoint(self):
        simulation = self.simulation()
        simulation.add_agent(1, LiquidityProvider, 100_000)
        recorder = MarketRecorder()
        recorder.attach(simulation)
        simulation.start()
        simulation.run(103)
        recorder.detach()
        self.assertEqual((RecorderConfig().market_interval, RecorderConfig().portfolio_interval,
                          RecorderConfig().orderbook_interval, RecorderConfig().depth),
                         (10, 100, 100, 5))
        self.assertEqual([row["event_index"] for row in recorder.get_dataset("market")],
                         [*range(0, 101, 10), 103])
        self.assertEqual([row["event_index"] for row in recorder.get_dataset("portfolios")],
                         [0, 100, 103])
        self.assertEqual({row["event_index"] for row in recorder.get_dataset("orderbook")},
                         {100, 103})
        self.assertEqual(len(recorder.get_dataset("orders")), 2 + 4 * 102)

    def test_total_pnl_preserves_small_change_with_large_cash_balance(self):
        simulation = self.simulation()
        buyer = simulation.add_agent(1, PassiveAgent, 2**62)
        seller = simulation.add_agent(2, PassiveAgent, 2**62)
        recorder = MarketRecorder()
        recorder.attach(simulation)
        seller.submit_limit_order(tc.Side.SELL, 101, 1, 0)
        seller.submit_limit_order(tc.Side.SELL, 105, 1, 0)
        self.assertTrue(buyer.submit_market_order(tc.Side.BUY, 1, 0).accepted)
        buyer.submit_limit_order(tc.Side.BUY, 101, 1, 0)
        simulation.start()
        recorder.detach()
        portfolios = recorder.get_dataset("portfolios")
        self.assertEqual([(row["mark_price"], row["total_pnl"]) for row in portfolios],
                         [(103.0, 2.0), (103.0, -2.0)])

    def test_edge_populations_and_tight_risk_under_high_volatility(self):
        limits = tc.RiskLimits()
        limits.max_long_position = 3
        limits.max_short_position = 4
        limits.max_order_quantity = 2
        configurations = (
            (NoiseTrader, {"max_quantity": 2}),
            (InformedTrader, {"max_quantity": 2}),
            (LiquidityProvider, {"quote_quantity": 2}),
        )
        for strategy, kwargs in configurations:
            with self.subTest(strategy=strategy):
                simulation = self.simulation(limits, volatility=80)
                for trader_id in range(1, 5):
                    simulation.add_agent(trader_id, strategy, 110, agent_kwargs=kwargs)
                simulation.set_event_sink(
                    lambda event: self.check_invariants(simulation, limits, event.fundamental_value)
                )
                simulation.start()
                simulation.run(500)
                if strategy is InformedTrader:
                    self.assertIsNone(simulation.get_market_snapshot().best_bid)
                    self.assertIsNone(simulation.get_market_snapshot().last_trade_price)

    def check_invariants(self, simulation, limits, mark):
        market = simulation.get_market_snapshot(500)
        if market.best_bid is not None and market.best_ask is not None:
            self.assertLess(market.best_bid, market.best_ask)
        cash, position, pnl = 0, 0, []
        levels = {"BUY": Counter(), "SELL": Counter()}
        for trader_id in simulation.trader_ids:
            portfolio = simulation.get_portfolio(trader_id)
            exposure = simulation.get_exposure(trader_id)
            active = simulation.get_active_orders(trader_id)
            expected = Counter()
            reserved = 0
            for snapshot in active:
                order = snapshot.order
                self.assertEqual(order.trader_id, trader_id)
                self.assertTrue(snapshot.is_active)
                self.assertEqual(order.type, tc.OrderType.LIMIT)
                self.assertGreater(order.remaining_quantity, 0)
                self.assertLessEqual(order.quantity, limits.max_order_quantity)
                self.assertLessEqual(order.price * order.quantity, limits.max_order_notional)
                side = order.side.name
                expected[side] += order.remaining_quantity
                levels[side][order.price] += order.remaining_quantity
                if side == "BUY":
                    reserved += order.price * order.remaining_quantity

            self.assertEqual(
                (exposure.outstanding_buy_quantity, exposure.outstanding_sell_quantity,
                 exposure.reserved_cash, exposure.active_order_count),
                (expected["BUY"], expected["SELL"], reserved, len(active)),
            )
            self.assertLessEqual(portfolio.position + expected["BUY"], limits.max_long_position)
            self.assertLessEqual(-portfolio.position + expected["SELL"], limits.max_short_position)
            if limits.enforce_cash_limit:
                self.assertGreaterEqual(portfolio.cash, reserved)
            delta = portfolio.cash - portfolio.initial_cash
            cash += delta
            position += portfolio.position
            pnl.append(delta + portfolio.position * mark)
        self.assertEqual((cash, position), (0, 0))
        self.assertAlmostEqual(math.fsum(pnl), 0.0, delta=1e-8)
        self.assertEqual(dict(levels["BUY"]), {level.price: level.quantity for level in market.bids})
        self.assertEqual(dict(levels["SELL"]), {level.price: level.quantity for level in market.asks})

    def test_exported_requests_and_trades_reconstruct_each_traders_ledger(self):
        limits = tc.RiskLimits()
        limits.max_order_quantity = 4
        limits.max_long_position = limits.max_short_position = 18
        simulation = self.simulation(limits)
        agents = {}
        for trader_id, strategy in enumerate(
            [NoiseTrader] * 6 + [InformedTrader] * 2 + [LiquidityProvider] * 2, 1
        ):
            kwargs = {"quote_quantity": 4} if strategy is LiquidityProvider else {"max_quantity": 6}
            agents[trader_id] = simulation.add_agent(trader_id, strategy, 10_000, agent_kwargs=kwargs)
        recorder = MarketRecorder(RecorderConfig(market_interval=10, portfolio_interval=1, depth=3),
                                  metadata={"hidden_parameter": 123})
        recorder.attach(simulation)
        simulation.set_event_sink(
            lambda event: self.check_invariants(simulation, limits, event.fundamental_value)
        )
        simulation.start()
        simulation.run(850)
        recorder.detach()

        with tempfile.TemporaryDirectory() as path:
            research, restricted = Path(path) / "research", Path(path) / "restricted"
            recorder.export_research(research)
            recorder.export_trader(restricted, 1)
            self.reconcile(simulation, agents, research, restricted)

    def reconcile(self, simulation, agents, research, restricted):
        portfolios = self.read_csv(research, "portfolios")
        orders = self.read_csv(research, "orders")
        trades = self.read_csv(research, "trades")
        self.assertTrue(trades)
        trade_ids = [int(row["trade_id"]) for row in trades]
        self.assertEqual(trade_ids, list(range(1, len(trades) + 1)))
        fills = defaultdict(list)
        for trade in trades:
            fills[int(trade["event_index"]), int(trade["request_index"])].append(trade)
        requests = defaultdict(list)
        for row in orders:
            requests[int(row["event_index"])].append(row)

        cash = {trader: 10_000 for trader in agents}
        positions = {trader: 0 for trader in agents}
        lifecycle = {}
        rejected = cancelled = 0
        for event in range(simulation.event_count + 1):
            for ordinal, row in enumerate(requests[event], 1):
                self.assertEqual(row["request_index"], str(ordinal))
                order_id, trader = int(row["order_id"]), int(row["trader_id"])
                if row["action"] == "cancel":
                    if row["success"] == "True":
                        state = lifecycle[order_id]
                        self.assertEqual((state["trader"], state["remaining"]),
                                         (trader, int(row["cancelled_quantity"])))
                        state["status"] = "CANCELLED"
                        cancelled += 1
                    continue
                self.assertNotIn(order_id, lifecycle)
                lifecycle[order_id] = dict(
                    trader=trader, side=row["side"], remaining=int(row["requested_quantity"]),
                    status=row["status"],
                )
                trade_rows = fills.pop((event, ordinal), [])
                self.assertEqual(sum(int(trade["quantity"]) for trade in trade_rows),
                                 int(row["filled_quantity"]))
                if row["success"] == "False":
                    self.assertEqual(row["status"], "REJECTED")
                    rejected += 1
                for trade in trade_rows:
                    price, quantity = int(trade["price"]), int(trade["quantity"])
                    self.assertGreater(price, 0)
                    self.assertGreater(quantity, 0)
                    aggressor = trade["aggressor_side"]
                    self.assertEqual(aggressor, row["side"])
                    for side, trader_key, order_key, sign in (
                        ("BUY", "buyer_id", "buy_order_id", 1),
                        ("SELL", "seller_id", "sell_order_id", -1),
                    ):
                        key, owner = int(trade[order_key]), int(trade[trader_key])
                        state = lifecycle[key]
                        self.assertEqual((state["trader"], state["side"]), (owner, side))
                        if side == aggressor:
                            self.assertEqual(key, order_id)
                        state["remaining"] -= quantity
                        self.assertGreaterEqual(state["remaining"], 0)
                        if key != order_id:
                            state["status"] = "PARTIALLY_FILLED" if state["remaining"] else "FILLED"
                        cash[owner] -= sign * price * quantity
                        positions[owner] += sign * quantity
                self.assertEqual(lifecycle[order_id]["remaining"], int(row["remaining_quantity"]))
            block = portfolios[event * len(agents):(event + 1) * len(agents)]
            self.assertEqual(len(block), len(agents))
            for row in block:
                self.assertEqual(int(row["event_index"]), event)
                trader = int(row["trader_id"])
                self.assertEqual((int(row["cash"]), int(row["position"])),
                                 (cash[trader], positions[trader]))
        self.assertEqual(fills, {})
        self.assertGreater(rejected, 0)
        self.assertGreater(cancelled, 0)
        for order_id, state in lifecycle.items():
            order = agents[state["trader"]].get_order(order_id).order
            self.assertEqual((order.status.name, order.remaining_quantity),
                             (state["status"], state["remaining"]))
        for row in portfolios[:len(agents)]:
            self.assertEqual(row["mark_price"], "")
        self.assertEqual(int(portfolios[-1]["event_index"]), simulation.event_count)
        market = self.read_csv(research, "market")
        self.assertEqual((market[0]["event_index"], market[-1]["event_index"]), ("0", "850"))
        self.assertLess(len(market), simulation.event_count)
        config = json.loads((restricted / "config.json").read_text())
        self.assertEqual(set(config), {"schema_version", "mark_policy", "trader_id"})
        own_trades = self.read_csv(restricted, "executions")
        expected = {row["trade_id"]: row for row in trades if "1" in (row["buyer_id"], row["seller_id"])}
        self.assertEqual({row["trade_id"] for row in own_trades}, set(expected))
        self.assertTrue(any(row["aggressor_side"] == "SELL" and row["buy_order_id"]
                            or row["aggressor_side"] == "BUY" and row["sell_order_id"]
                            for row in own_trades))
        for row in own_trades:
            for field in ("buy_order_id", "sell_order_id"):
                self.assertTrue(row[field] == "" or lifecycle[int(row[field])]["trader"] == 1)


if __name__ == "__main__":
    unittest.main()
