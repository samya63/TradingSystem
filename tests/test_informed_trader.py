import random
import unittest
from types import SimpleNamespace
from unittest.mock import patch

import trading_core as tc
from agents import InformedTrader
from agents.informed_trader import InformedTrader as DirectInformedTrader


class InformedTraderTests(unittest.TestCase):
    def setUp(self):
        exchange = tc.Exchange(tc.RiskLimits(), 100)
        for trader_id in (1, 2):
            self.assertTrue(exchange.register_trader(trader_id, 100_000))
        self.exchange = exchange
        self.gateway = exchange.create_gateway(1)
        self.maker = exchange.create_gateway(2)
        self.trader = InformedTrader(1, self.gateway, seed=42)

    def rest(self, side, price, quantity):
        report = self.maker.submit_limit_order(side, price, quantity, 0)
        self.assertEqual(report.status, tc.OrderStatus.RESTING)
        return report.order_id

    def test_constructor_defaults_and_custom_values(self):
        self.assertIs(InformedTrader, DirectInformedTrader)
        self.assertEqual(self.trader.get_signal_noise(), 2.0)
        trader = InformedTrader(1, self.gateway, signal_noise=0, min_edge=0,
                                min_quantity=3, max_quantity=3, seed="custom")
        self.assertEqual(trader.get_signal_noise(), 0.0)
        self.rest(tc.Side.SELL, 100, 5)
        trader.receive_signal(100.5, 1)
        trader.on_step(1)
        self.assertEqual(trader.get_portfolio().position, 3)

    def test_constructor_rejects_invalid_types(self):
        for field, values in {
            "trader_id": (True, "1", 1.0),
            "gateway": (self.exchange, None),
            "signal_noise": (False, "2", None, 2j),
            "min_edge": (True, "2", None, 2j),
            "min_quantity": (False, "2", 2.0),
            "max_quantity": (True, "2", 2.0),
            "seed": (True, object()),
        }.items():
            for value in values:
                with self.subTest(field=field, value=value), self.assertRaises(TypeError):
                    InformedTrader(**({"trader_id": 1, "gateway": self.gateway} | {field: value}))

    def test_constructor_rejects_invalid_values(self):
        non_finite = (float("nan"), float("inf"), float("-inf"))
        for field in ("signal_noise", "min_edge"):
            for value in (*non_finite, -1, 10**400):
                with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                    InformedTrader(1, self.gateway, **{field: value})
        for kwargs in ({"trader_id": -1}, {"trader_id": 2**64}, {"min_quantity": 0},
                       {"min_quantity": 3, "max_quantity": 2}, {"seed": float("inf")}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                InformedTrader(**({"trader_id": 1, "gateway": self.gateway} | kwargs))

    def test_invalid_signals_preserve_previous_delivery(self):
        self.rest(tc.Side.SELL, 100, 2)
        self.trader.receive_signal(110, 2)
        for signal, timestamp, error in (
            (True, 2, TypeError), ("110", 2, TypeError), (None, 2, TypeError),
            (float("nan"), 2, ValueError), (float("inf"), 2, ValueError),
            (float("-inf"), 2, ValueError), (10**400, 2, ValueError),
            (115, True, TypeError), (115, 2.0, TypeError), (115, "2", TypeError),
            (115, -1, ValueError), (115, 2**64, ValueError),
            (80, 1, ValueError),
        ):
            with self.subTest(signal=signal, timestamp=timestamp), self.assertRaises(error):
                self.trader.receive_signal(signal, timestamp)
        self.trader.on_step(2)
        self.assertGreater(self.trader.get_portfolio().position, 0)
        with self.assertRaises(ValueError):
            self.trader.receive_signal(80, 1)

    def test_missing_future_and_stale_signals_do_not_observe_market(self):
        with patch.object(self.trader, "get_market_snapshot") as observe:
            self.trader.on_step(0)
            self.trader.receive_signal(110, 2)
            self.trader.on_step(1)
            self.trader.on_step(3)
        observe.assert_not_called()

    def test_future_signal_is_available_at_its_timestamp(self):
        self.rest(tc.Side.SELL, 100, 1)
        self.trader.receive_signal(105, 2**64 - 1)
        self.trader.on_step(1)
        self.assertEqual(self.trader.get_portfolio().position, 0)
        self.trader.on_step(2**64 - 1)
        self.assertEqual(self.trader.get_portfolio().position, 1)

    def test_empty_book_consumes_signal(self):
        self.trader.receive_signal(110, 1)
        with patch.object(self.trader, "get_market_snapshot",
                          wraps=self.trader.get_market_snapshot) as observe:
            self.trader.on_step(1)
            self.rest(tc.Side.SELL, 100, 2)
            self.trader.on_step(1)
        observe.assert_called_once_with(1, depth=1)
        self.assertEqual(self.trader.get_portfolio().position, 0)

    def test_edge_threshold_uses_executable_prices(self):
        self.rest(tc.Side.BUY, 90, 10)
        self.rest(tc.Side.SELL, 110, 10)
        for timestamp, signal in enumerate((100, 105, 95, 112, 88), 1):
            self.trader.receive_signal(signal, timestamp)
            with patch.object(self.trader, "submit_market_order") as submit:
                self.trader.on_step(timestamp)
            submit.assert_not_called()

    def test_ask_only_buy_caps_size_and_does_not_sweep(self):
        trader = InformedTrader(1, self.gateway, min_quantity=5, max_quantity=5)
        self.rest(tc.Side.SELL, 100, 2)
        deeper = self.rest(tc.Side.SELL, 101, 10)
        trader.receive_signal(120, 1)
        with patch.object(trader, "submit_market_order", wraps=trader.submit_market_order) as order:
            trader.on_step(1)
            trader.on_step(1)
        order.assert_called_once_with(tc.Side.BUY, 2, 1)
        self.assertEqual(self.maker.get_order(deeper).order.remaining_quantity, 10)
        portfolio = trader.get_portfolio()
        self.assertEqual((portfolio.position, portfolio.cash), (2, 99_800))
        self.assertEqual(trader.get_active_orders(), [])

    def test_bid_only_sell_caps_size_and_does_not_sweep(self):
        trader = InformedTrader(1, self.gateway, min_quantity=5, max_quantity=5)
        self.rest(tc.Side.BUY, 100, 3)
        deeper = self.rest(tc.Side.BUY, 99, 10)
        trader.receive_signal(-1, 0)
        with patch.object(trader, "submit_market_order", wraps=trader.submit_market_order) as order:
            trader.on_step(0)
        order.assert_called_once_with(tc.Side.SELL, 3, 0)
        self.assertEqual(self.maker.get_order(deeper).order.remaining_quantity, 10)
        portfolio = trader.get_portfolio()
        self.assertEqual((portfolio.position, portfolio.cash), (-3, 100_300))
        self.assertEqual(trader.get_active_orders(), [])

    def test_ignores_nonpositive_liquidity(self):
        for quantity in (0, -1):
            market = SimpleNamespace(asks=[SimpleNamespace(price=100, quantity=quantity)], bids=[])
            self.trader.receive_signal(110, 1)
            with (
                patch.object(self.trader, "get_market_snapshot", return_value=market),
                patch.object(self.trader, "submit_market_order") as submit,
            ):
                self.trader.on_step(1)
            submit.assert_not_called()

    def test_risk_rejection_consumes_signal_without_retry(self):
        self.rest(tc.Side.SELL, 100, 10)
        limits = tc.RiskLimits()
        limits.max_order_quantity = 1
        self.exchange.set_risk_limits(limits)
        trader = InformedTrader(1, self.gateway, min_quantity=2, max_quantity=2)
        reports = []

        def submit(*args):
            report = self.gateway.submit_market_order(*args)
            reports.append(report)
            return report

        trader.receive_signal(110, 1)
        with patch.object(trader, "submit_market_order", side_effect=submit) as attempt:
            trader.on_step(1)
            trader.on_step(1)
            attempt.assert_called_once_with(tc.Side.BUY, 2, 1)
            trader.receive_signal(110, 1)
            trader.on_step(1)
        self.assertEqual(attempt.call_count, 2)
        for report in reports:
            self.assertFalse(report.accepted)
            self.assertEqual(report.risk_reject_reason, tc.RiskRejectReason.ORDER_QUANTITY_LIMIT)
        self.assertEqual(trader.get_portfolio().position, 0)
        self.assertEqual(trader.get_active_orders(), [])

    def test_seeded_quantities_and_independent_rng(self):
        first = InformedTrader(1, self.gateway, min_quantity=2, max_quantity=5, seed=42)
        second = InformedTrader(2, self.maker, min_quantity=2, max_quantity=5, seed=42)
        self.rest(tc.Side.SELL, 100, 100)
        initial_state = second._rng.getstate()
        global_state = random.getstate()

        def sample(agent):
            with patch.object(agent, "submit_market_order") as submit:
                for time in range(10):
                    agent.receive_signal(120, time)
                    agent.on_step(time)
            return [call.args for call in submit.call_args_list]

        orders = sample(first)
        self.assertEqual(second._rng.getstate(), initial_state)
        self.assertNotEqual(first._rng.getstate(), initial_state)
        self.assertEqual(sample(second), orders)
        self.assertEqual(random.getstate(), global_state)
        self.assertEqual(len(orders), 10)
        for time, (side, quantity, timestamp) in enumerate(orders):
            self.assertEqual((side, timestamp), (tc.Side.BUY, time))
            self.assertTrue(2 <= quantity <= 5)


if __name__ == "__main__":
    unittest.main()
