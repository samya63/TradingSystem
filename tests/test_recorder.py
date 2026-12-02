import csv
import json
import random
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import trading_core as tc
from agents import Agent, InformedTrader, LiquidityProvider, NoiseTrader
from simulator import MarketRecorder, MarketSimulator, RandomWalk, RecorderConfig, SimulatorConfig, SimulatorState


class ScriptedAgent(Agent):
    def __init__(self, trader_id, gateway, *, seed=None, action=None):
        super().__init__(trader_id, gateway, seed)
        self.action = action

    def on_step(self, timestamp):
        if self.action is not None:
            self.action(self, timestamp)


class RecorderTests(unittest.TestCase):
    def simulator(self):
        return MarketSimulator(SimulatorConfig(seed=42, time_step=0.25),
                               lambda seed: RandomWalk(117, volatility=0, seed=seed))

    def setup_script(self, action, config=None):
        sim = self.simulator()
        recorder = MarketRecorder(config, metadata={"private_marker": "secret-run-config"})
        recorder.attach(sim)
        maker = sim.add_agent(1, ScriptedAgent, 100_000)
        taker = sim.add_agent(2, ScriptedAgent, 100_000, agent_kwargs={"action": action})
        return sim, recorder, maker, taker

    def csv_rows(self, path):
        with path.open(newline="", encoding="utf-8") as file:
            reader = csv.DictReader(file)
            return reader.fieldnames, list(reader)

    def test_exact_requests_multilevel_trades_and_market_remainder(self):
        def action(agent, timestamp):
            report = agent.submit_market_order(tc.Side.BUY, 9, timestamp)
            self.assertTrue(report.accepted)
            self.assertEqual(report.filled_quantity, 5)
            agent.submit_limit_order(tc.Side.BUY, 100, 0, timestamp)
            agent.cancel_order(987654)

        sim, recorder, maker, _ = self.setup_script(action)
        first = maker.submit_limit_order(tc.Side.SELL, 101, 2, 0).order_id
        second = maker.submit_limit_order(tc.Side.SELL, 102, 3, 0).order_id
        maker.submit_limit_order(tc.Side.BUY, 99, 2, 0)
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange", return_value=1):
            sim.step()
        recorder.finalize()
        trades = recorder.get_dataset("trades")
        self.assertEqual([(row["trade_id"], row["request_index"], row["price"], row["quantity"])
                          for row in trades], [(1, 1, 101, 2), (2, 1, 102, 3)])
        self.assertEqual([row["sell_order_id"] for row in trades], [first, second])
        self.assertTrue(all((row["buyer_id"], row["seller_id"], row["aggressor_side"]) ==
                            (2, 1, "BUY") for row in trades))
        self.assertLess(trades[0]["sequence"], trades[1]["sequence"])
        rows = recorder.get_dataset("orders")
        self.assertEqual([row["event_index"] for row in rows], [0, 0, 0, 1, 1, 1])
        market, rejected, failed_cancel = rows[-3:]
        self.assertEqual((market["status"], market["cancelled_quantity"],
                          market["best_bid_before"], market["best_ask_before"],
                          market["midpoint_before"]), ("CANCELLED", 4, 99, 101, 100.0))
        self.assertEqual(rejected["risk_reject_reason"], "INVALID_ORDER")
        self.assertFalse(failed_cancel["success"])
        self.assertEqual(failed_cancel["exchange_reject_reason"], "ORDER_NOT_FOUND")
        for order_id in (first, second):
            self.assertEqual(maker.get_order(order_id).order.status, tc.OrderStatus.FILLED)
        self.assertFalse(hasattr(maker._gateway, "drain_recorded_requests"))

    def test_passive_partial_fill_then_cancel(self):
        def action(agent, timestamp):
            agent.submit_market_order(tc.Side.BUY, 2, timestamp)

        sim, recorder, maker, _ = self.setup_script(action)
        order_id = maker.submit_limit_order(tc.Side.SELL, 101, 5, 0).order_id
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange", return_value=1):
            sim.step()
        self.assertEqual(maker.get_order(order_id).order.status, tc.OrderStatus.PARTIALLY_FILLED)
        self.assertTrue(maker.cancel_order(order_id).success)
        recorder.detach()
        trade, = recorder.get_dataset("trades")
        cancel = recorder.get_dataset("orders")[-1]
        self.assertEqual((trade["sell_order_id"], trade["quantity"]), (order_id, 2))
        self.assertEqual((cancel["event_index"], cancel["request_index"], cancel["phase"]),
                         (1, 2, "outside_activation"))
        self.assertEqual((cancel["status"], cancel["filled_quantity"], cancel["cancelled_quantity"]),
                         ("CANCELLED", 2, 3))

    def test_sampling_depth_initial_final_and_portfolio_mark(self):
        config = RecorderConfig(market_interval=2, portfolio_interval=3, orderbook_interval=4,
                                depth=1, portfolio_trader_ids=(1,))
        sim, recorder, maker, taker = self.setup_script(None, config)
        sim.start()
        maker.submit_limit_order(tc.Side.BUY, 98, 4, 0)
        maker.submit_limit_order(tc.Side.BUY, 97, 7, 0)
        sim.run(2)
        taker.submit_market_order(tc.Side.SELL, 1, 2)
        sim.run(3)
        recorder.finalize()
        recorder.finalize()
        markets = recorder.get_dataset("market")
        self.assertEqual([row["event_index"] for row in markets], [0, 2, 4, 5])
        self.assertIsNone(markets[0]["best_bid"])
        self.assertIsNone(markets[0]["bid_depth_quantity"])
        self.assertIsNone(markets[1]["best_ask"])
        self.assertIsNone(markets[1]["midpoint"])
        self.assertEqual((markets[1]["bid_depth_quantity"], markets[1]["best_bid_quantity"]), (4, 4))
        book = recorder.get_dataset("orderbook")
        self.assertEqual([(row["event_index"], row["side"], row["price"]) for row in book],
                         [(4, "BUY", 98), (5, "BUY", 98)])
        portfolios = recorder.get_dataset("portfolios")
        self.assertEqual([(row["event_index"], row["trader_id"]) for row in portfolios],
                         [(0, 1), (3, 1), (5, 1)])
        final = portfolios[-1]
        self.assertEqual((final["position"], final["mark_price"], final["total_pnl"]), (1, 98, 0))
        self.assertEqual(final["reserved_cash"], 98 * 3 + 97 * 7)
        self.assertEqual(final["outstanding_buy_quantity"], 10)
        self.assertEqual(len(recorder.get_dataset("fundamental")), 6)

    def test_zero_events_empty_csv_and_independent_dataset_selection(self):
        sim, recorder, _, _ = self.setup_script(None, RecorderConfig(
            datasets={"market", "orders", "trades", "orderbook", "portfolios"}
        ))
        sim.start()
        sim.run(0)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            recorder.export_research(path)
            self.assertEqual({item.name for item in path.iterdir()},
                             {"market.csv", "orders.csv", "trades.csv", "orderbook.csv",
                              "portfolios.csv", "config.json", "summary.json"})
            for name in ("orders", "trades", "orderbook"):
                fields, rows = self.csv_rows(path / f"{name}.csv")
                self.assertIn("event_index", fields)
                self.assertEqual(rows, [])
            _, market = self.csv_rows(path / "market.csv")
            self.assertEqual((len(market), market[0]["best_bid"], market[0]["best_ask"]), (1, "", ""))
            self.assertEqual(json.loads((path / "summary.json").read_text())["completed_events"], 0)

    def test_orders_and_trades_can_be_recorded_independently(self):
        for dataset in ("orders", "trades"):
            with self.subTest(dataset=dataset):
                def action(agent, timestamp):
                    agent.submit_market_order(tc.Side.BUY, 1, timestamp)

                sim, recorder, maker, _ = self.setup_script(
                    action, RecorderConfig(datasets={dataset})
                )
                maker.submit_limit_order(tc.Side.SELL, 101, 1, 0)
                sim.start()
                with patch.object(sim._scheduler_rng, "randrange", return_value=1):
                    sim.step()
                recorder.detach()
                rows = recorder.get_dataset(dataset)
                self.assertEqual(len(rows), 2 if dataset == "orders" else 1)
                rows[-1]["event_index"] = -1
                self.assertEqual(recorder.get_dataset(dataset)[-1]["event_index"], 1)
                other = "trades" if dataset == "orders" else "orders"
                self.assertEqual(recorder.get_dataset(other), [])

    def test_private_signal_and_diagnostics(self):
        class DiagnosticInformedTrader(InformedTrader):
            def on_step(self, timestamp):
                self.record_diagnostic("score", 1.5)
                self.record_diagnostic("score", 2)
                super().on_step(timestamp)

        sim = self.simulator()
        recorder = MarketRecorder()
        recorder.attach(sim)
        trader = sim.add_agent(5, DiagnosticInformedTrader, 1000, agent_kwargs={"signal_noise": 0})
        sim.start()
        sim.step()
        diagnostic = recorder.get_dataset("diagnostics", trader_id=5)
        self.assertEqual([(row["observation_index"], row["name"], row["value"]) for row in diagnostic],
                         [(1, "score", 1.5), (2, "score", 2.0)])
        self.assertEqual(recorder.get_dataset("private_signals"), [
            dict(event_index=1, timestamp=1, trader_id=5, signal=117.0)
        ])
        trader.record_diagnostic("outside step", 7)
        self.assertEqual(len(recorder.get_dataset("diagnostics")), 2)
        for name, value, error in (("", 1, ValueError), (None, 1, TypeError), ("x", True, TypeError),
                                    ("x", "1", TypeError), ("x", float("nan"), ValueError),
                                    ("x", float("inf"), ValueError)):
            with self.subTest(name=name, value=value), self.assertRaises(error):
                trader.record_diagnostic(name, value)

    def test_restricted_export_allowlists_and_counterparty_redaction(self):
        class PrivateDiagnosticTrader(InformedTrader):
            def on_step(self, timestamp):
                self.record_diagnostic(f"trader-{self.get_trader_id()}-diagnostic", 2)
                super().on_step(timestamp)

        sim = self.simulator()
        recorder = MarketRecorder(metadata={"some_secret": "private-metadata"})
        recorder.attach(sim)
        opponent = sim.add_agent(1, PrivateDiagnosticTrader, 11_111,
                                 agent_kwargs={"signal_noise": 0, "min_edge": 100})
        chosen = sim.add_agent(2, PrivateDiagnosticTrader, 22_222,
                               agent_kwargs={"signal_noise": 0}, seed=b"private-seed")
        foreign_order = opponent.submit_limit_order(tc.Side.SELL, 101, 2, 0).order_id
        chosen.cancel_order(foreign_order)
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange", side_effect=[0, 1]):
            sim.run(2)
        with tempfile.TemporaryDirectory() as directory:
            research, restricted = (Path(directory) / name for name in ("full", "restricted"))
            recorder.export_research(research)
            recorder.export_trader(restricted, 2)
            self.assertEqual({p.name for p in restricted.iterdir()}, {
                "config.json", "summary.json", "market.csv", "orderbook.csv", "trades.csv",
                "executions.csv", "orders.csv", "portfolios.csv", "diagnostics.csv", "private_signals.csv",
            })
            self.assertTrue((research / "fundamental.csv").exists())
            self.assertTrue((research / "activations.csv").exists())
            self.assertEqual(json.loads((restricted / "summary.json").read_text()), {"completed_events": 2})
            config = json.loads((restricted / "config.json").read_text())
            self.assertEqual(set(config), {"schema_version", "trader_id", "mark_policy"})
            full = json.loads((research / "config.json").read_text())
            self.assertEqual(full["experiment"]["traders"][1]["seed"]["hex"], b"private-seed".hex())
            self.assertEqual(full["metadata"], {"some_secret": "private-metadata"})
            for name in ("orders", "portfolios", "diagnostics", "private_signals"):
                _, rows = self.csv_rows(restricted / f"{name}.csv")
                self.assertTrue(rows)
                self.assertEqual({row["trader_id"] for row in rows}, {"2"})
            _, orders = self.csv_rows(restricted / "orders.csv")
            cancel = next(row for row in orders if row["action"] == "cancel")
            self.assertEqual((cancel["order_id"], cancel["exchange_reject_reason"]), ("", "ORDER_NOT_FOUND"))
            fields, tape = self.csv_rows(restricted / "trades.csv")
            self.assertEqual(set(fields), {"trade_id", "event_index", "timestamp", "price",
                                           "quantity", "aggressor_side"})
            self.assertEqual(len(tape), 1)
            _, executions = self.csv_rows(restricted / "executions.csv")
            self.assertEqual(executions[0]["trade_id"], tape[0]["trade_id"])
            self.assertTrue(executions[0]["buy_order_id"])
            self.assertEqual(executions[0]["sell_order_id"], "")
            self.assertEqual((restricted / "market.csv").read_bytes(), (research / "market.csv").read_bytes())
            self.assertEqual((restricted / "orderbook.csv").read_bytes(),
                             (research / "orderbook.csv").read_bytes())
            with self.assertRaises(FileExistsError):
                recorder.export_trader(research, 2)
            with self.assertRaises(KeyError):
                recorder.export_trader(Path(directory) / "unknown", 99)

    def test_attachment_detachment_and_disabled_recording(self):
        sim, recorder, _, _ = self.setup_script(None)
        with self.assertRaises(RuntimeError):
            MarketRecorder().attach(sim)
        sim.start()
        sim.step()
        recorder.detach()
        sim.step()
        self.assertEqual(len(recorder.get_dataset("activations")), 1)
        self.assertEqual(sim._exchange.drain_recorded_requests(), [])
        with self.assertRaises(RuntimeError):
            recorder.attach(self.simulator())
        with self.assertRaises(RuntimeError):
            MarketRecorder().attach(sim)
        disabled_sim, disabled, maker, _ = self.setup_script(None, RecorderConfig(enabled=False))
        maker.submit_limit_order(tc.Side.BUY, 99, 1, 0)
        disabled_sim.start()
        disabled_sim.step()
        disabled.detach()
        self.assertEqual(disabled.get_dataset("orders"), [])
        self.assertEqual(disabled_sim._exchange.drain_recorded_requests(), [])

    def test_recording_failure_detaches_after_completed_event(self):
        sim, recorder, _, _ = self.setup_script(None)
        sim.start()
        with patch.object(recorder, "_sample", side_effect=OSError("recording failure")):
            with self.assertRaisesRegex(OSError, "recording failure"):
                sim.run(3)
        self.assertEqual(sim.state, SimulatorState.RUNNING)
        self.assertEqual(sim.event_count, 1)
        self.assertIsNone(sim._recorder)
        sim.step()
        with tempfile.TemporaryDirectory() as directory:
            recorder.export_research(directory)
            summary = json.loads((Path(directory) / "summary.json").read_text())
            self.assertEqual((summary["recording_error"], summary["completed_events"]), ("OSError", 1))

    def test_failed_activation_preserves_completed_requests_without_replay(self):
        def action(agent, timestamp):
            agent.submit_limit_order(tc.Side.BUY, 99, 1, timestamp)
            raise RuntimeError("strategy failure")

        sim, recorder, _, _ = self.setup_script(action)
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange", return_value=1):
            with self.assertRaisesRegex(RuntimeError, "strategy failure"):
                sim.step()
        self.assertEqual((sim.event_count, sim.state), (0, SimulatorState.FAILED))
        recorder.detach()
        row, = recorder.get_dataset("orders")
        self.assertEqual((row["event_index"], row["phase"]), (1, "failed_activation"))
        self.assertEqual(recorder.get_dataset("activations"), [])
        self.assertEqual(len(sim.get_active_orders(2)), 1)

    def test_long_seeded_mixed_run_split_batches_and_disabled_equivalence(self):
        def run(record, batches):
            sim = self.simulator()
            recorder = None
            if record:
                recorder = MarketRecorder(RecorderConfig(market_interval=31, portfolio_interval=50,
                                                         orderbook_interval=43, depth=2))
                recorder.attach(sim)
            for trader, agent in enumerate((NoiseTrader, NoiseTrader, InformedTrader,
                                            LiquidityProvider), 1):
                sim.add_agent(trader, agent, 100_000)
            sim.start()
            for count in batches:
                sim.run(count)
            state = (sim.get_market_snapshot().last_trade_price, sim.fundamental_value,
                     [(sim.get_portfolio(key).cash, sim.get_portfolio(key).position,
                       tuple(item.order.id for item in sim.get_active_orders(key)))
                      for key in sim.trader_ids])
            if recorder is None:
                return state, None
            recorder.detach()
            return state, {name: recorder.get_dataset(name) for name in RecorderConfig().datasets}

        before = random.getstate()
        first = run(True, [800, 1200])
        second = run(True, [2000])
        unrecorded, _ = run(False, [2000])
        self.assertEqual(first, second)
        self.assertEqual(first[0], unrecorded)
        self.assertEqual(random.getstate(), before)
        trades = first[1]["trades"]
        self.assertGreater(len(trades), 100)
        self.assertEqual(len(trades), len({row["trade_id"] for row in trades}))

    def test_configuration_validation(self):
        for kwargs, error in (({"enabled": 1}, TypeError), ({"depth": False}, TypeError),
                              ({"orderbook_interval": 0}, ValueError),
                              ({"datasets": {"unknown"}}, ValueError),
                              ({"portfolio_trader_ids": [-1]}, ValueError)):
            with self.subTest(kwargs=kwargs), self.assertRaises(error):
                RecorderConfig(**kwargs)
        sim, recorder, _, _ = self.setup_script(None, RecorderConfig(portfolio_trader_ids=(9,)))
        with self.assertRaisesRegex(ValueError, "unregistered trader"):
            sim.start()
        self.assertIsNone(sim._recorder)
        sim.start()


if __name__ == "__main__":
    unittest.main()
