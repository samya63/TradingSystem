import unittest
from types import SimpleNamespace
from unittest.mock import patch

import trading_core as tc
from agents import LiquidityProvider
from agents.liquidity_provider import LiquidityProvider as DirectLiquidityProvider


BUY, SELL = tc.Side.BUY, tc.Side.SELL


class LiquidityProviderTests(unittest.TestCase):
    def setUp(self):
        exchange = tc.Exchange(tc.RiskLimits(), 100)
        for trader_id in (1, 2):
            self.assertTrue(exchange.register_trader(trader_id, 100_000))
        self.exchange = exchange
        self.gateway = exchange.create_gateway(1)
        self.other = exchange.create_gateway(2)

    def provider(self, **kwargs):
        return LiquidityProvider(1, self.gateway, **kwargs)

    def rest(self, side, price, quantity=10):
        report = self.other.submit_limit_order(side, price, quantity, 0)
        self.assertEqual(report.status, tc.OrderStatus.RESTING)
        return report.order_id

    def move_inventory(self, position):
        side, opposite = (BUY, SELL) if position > 0 else (SELL, BUY)
        self.rest(opposite, 100, abs(position))
        report = self.gateway.submit_market_order(side, abs(position), 0)
        self.assertEqual(report.status, tc.OrderStatus.FILLED)

    def quotes(self):
        return {
            item.order.side: (item.order.price, item.order.remaining_quantity)
            for item in self.gateway.get_active_orders()
        }

    def test_defaults_and_export(self):
        self.assertIs(LiquidityProvider, DirectLiquidityProvider)
        trader = self.provider()
        with patch.object(trader, "submit_market_order") as market_order:
            trader.on_step(1)
        market_order.assert_not_called()
        self.assertEqual(self.quotes(), {BUY: (98, 10), SELL: (102, 10)})
        self.assertEqual(trader.get_portfolio().position, 0)
        exposure = trader.get_exposure()
        self.assertEqual((exposure.outstanding_buy_quantity, exposure.outstanding_sell_quantity,
                          exposure.reserved_cash, exposure.active_order_count), (10, 10, 980, 2))

    def test_custom_spread_rounds_outward(self):
        self.provider(reference_price=103, half_spread=1.25, quote_quantity=3,
                      inventory_limit=7, inventory_sensitivity=0, seed="test").on_step(1)
        self.assertEqual(self.quotes(), {BUY: (101, 3), SELL: (105, 3)})

    def test_constructor_rejects_invalid_types_and_booleans(self):
        for field in ("trader_id", "reference_price", "quote_quantity", "inventory_limit",
                      "half_spread", "inventory_sensitivity"):
            for value in (True, False, "2", None, 2j):
                with self.subTest(field=field, value=value), self.assertRaises(TypeError):
                    LiquidityProvider(**({"trader_id": 1, "gateway": self.gateway} | {field: value}))
        for field in ("reference_price", "quote_quantity", "inventory_limit"):
            with self.subTest(field=field), self.assertRaises(TypeError):
                self.provider(**{field: 2.5})
        for kwargs in ({"gateway": self.exchange}, {"seed": True}, {"seed": object()}):
            with self.subTest(kwargs=kwargs), self.assertRaises(TypeError):
                LiquidityProvider(**({"trader_id": 1, "gateway": self.gateway} | kwargs))

    def test_constructor_rejects_invalid_values(self):
        for field in ("reference_price", "quote_quantity", "inventory_limit", "half_spread"):
            for value in (0, -1):
                with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                    self.provider(**{field: value})
        for field in ("half_spread", "inventory_sensitivity"):
            for value in (float("nan"), float("inf"), float("-inf"), 10**400):
                with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                    self.provider(**{field: value})
        for kwargs in ({"inventory_sensitivity": -0.1}, {"seed": float("inf")},
                       {"trader_id": -1}, {"trader_id": 2**64}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                LiquidityProvider(**({"trader_id": 1, "gateway": self.gateway} | kwargs))

    def test_fair_value_priority_including_one_sided_books(self):
        trader = self.provider(reference_price=105)
        cases = (
            ((100.5, 101, 99, 102), 100.5),
            ((None, 101, 99, None), 101),
            ((None, None, 99, None), 99),
            ((None, None, None, 102), 102),
            ((None, None, None, None), 105),
        )
        for (mid, last, bid, ask), expected in cases:
            with self.subTest(mid=mid, last=last, bid=bid, ask=ask):
                market = SimpleNamespace(mid_price=mid, last_trade_price=last,
                                         best_bid=bid, best_ask=ask)
                self.assertEqual(trader._fair_value(market), expected)

    def test_improves_quotes_without_crossing(self):
        self.rest(BUY, 96)
        self.rest(SELL, 104)
        trader = self.provider(half_spread=0.5)
        trader.on_step(1)
        self.assertEqual(self.quotes(), {BUY: (99, 10), SELL: (101, 10)})
        self.assertEqual(trader.get_portfolio().position, 0)
        self.assertIsNone(trader.get_market_snapshot(1).last_trade_price)

    def test_one_sided_book_clamps_skewed_quote_at_opposite_price(self):
        self.move_inventory(-10)
        self.rest(SELL, 101)
        self.provider(inventory_sensitivity=0.5).on_step(1)
        self.assertEqual(self.quotes(), {BUY: (100, 10), SELL: (107, 10)})
        self.assertEqual(self.gateway.get_portfolio().position, -10)

    def test_bid_only_book_clamps_ask_at_opposite_price(self):
        self.move_inventory(10)
        self.rest(BUY, 99)
        self.provider(inventory_sensitivity=0.5).on_step(1)
        self.assertEqual(self.quotes(), {BUY: (93, 10), SELL: (100, 10)})
        self.assertEqual(self.gateway.get_portfolio().position, 10)

    def test_ask_at_one_skips_bid(self):
        limits = self.exchange.get_risk_limits()
        limits.max_price_deviation = 1.0
        self.exchange.set_risk_limits(limits)
        self.rest(SELL, 1)
        self.provider().on_step(1)
        self.assertEqual(self.quotes(), {SELL: (3, 10)})

    def test_negative_reservation_uses_distinct_positive_ticks(self):
        self.move_inventory(10)
        limits = self.exchange.get_risk_limits()
        limits.max_price_deviation = 1.0
        self.exchange.set_risk_limits(limits)
        self.provider(inventory_sensitivity=1e6).on_step(1)
        self.assertEqual(self.quotes(), {BUY: (1, 10), SELL: (2, 10)})
        self.assertEqual(self.gateway.get_portfolio().position, 10)

    def test_unsafe_numeric_quotes_are_skipped(self):
        self.move_inventory(-2)
        for kwargs in (
            {"inventory_sensitivity": 1e308},
            {"inventory_sensitivity": 1e20},
            {"half_spread": 1e308, "inventory_sensitivity": 5e307},
            {"half_spread": 1e308, "inventory_sensitivity": 1e307},
            {"quote_quantity": 10**30, "inventory_limit": 10**31},
        ):
            with self.subTest(kwargs=kwargs):
                trader = self.provider(**kwargs)
                with patch.object(trader, "submit_limit_order") as submit:
                    trader.on_step(1)
                if kwargs.get("inventory_sensitivity") == 1e307:
                    submit.assert_called_once_with(BUY, 1, 10, 1)
                else:
                    submit.assert_not_called()

    def test_reference_that_overflows_float_skips_step(self):
        trader = self.provider(reference_price=10**400)
        with patch.object(trader, "submit_limit_order") as submit:
            trader.on_step(1)
        submit.assert_not_called()

    def test_inventory_limits_and_skew_in_both_directions(self):
        for position, expected in (
            (0, {BUY: (98, 10), SELL: (102, 10)}),
            (45, {BUY: (93, 5), SELL: (98, 10)}),
            (50, {SELL: (97, 10)}),
            (55, {SELL: (97, 10)}),
            (-45, {BUY: (102, 10), SELL: (107, 5)}),
            (-50, {BUY: (103, 10)}),
            (-55, {BUY: (103, 10)}),
        ):
            with self.subTest(position=position):
                self.setUp()
                if position:
                    self.move_inventory(position)
                trader = self.provider()
                with patch.object(trader, "submit_limit_order",
                                  wraps=trader.submit_limit_order) as submit:
                    trader.on_step(1)
                center = 100 - 0.1 * position
                self.assertEqual(trader._reservation_price(100, position), center)
                self.assertEqual(self.quotes(), expected)
                self.assertEqual([call.args for call in submit.call_args_list], [
                    (side, price, quantity, 1) for side, (price, quantity) in expected.items()
                ])

    def test_zero_sensitivity_keeps_fixed_quote_center_after_fill(self):
        self.move_inventory(20)
        self.provider(inventory_sensitivity=0).on_step(1)
        self.assertEqual(self.quotes(), {BUY: (98, 10), SELL: (102, 10)})

    def test_sizes_account_for_outstanding_exposure(self):
        trader = self.provider(inventory_limit=12)
        exposure = SimpleNamespace(outstanding_buy_quantity=4, outstanding_sell_quantity=6)
        with patch.object(trader, "get_exposure", return_value=exposure):
            trader.on_step(1)
        self.assertEqual(self.quotes(), {BUY: (98, 8), SELL: (102, 6)})

    def test_refresh_prices_from_fresh_market_and_cancels_own_only(self):
        trader = self.provider()
        trader.on_step(1)
        old_ids = {item.order.id for item in trader.get_active_orders()}
        other_id = self.rest(BUY, 97)
        trader.on_step(2)
        self.assertEqual(self.quotes(), {BUY: (95, 10), SELL: (99, 10)})
        for order_id in old_ids:
            self.assertEqual(trader.get_order(order_id).order.status, tc.OrderStatus.CANCELLED)
        self.assertTrue(self.other.get_order(other_id).is_active)
        self.assertEqual(len(trader.get_active_orders()), 2)

    def test_partial_fill_updates_portfolio_and_replacement_exposure(self):
        trader = self.provider()
        trader.on_step(1)
        bid = next(item.order for item in trader.get_active_orders() if item.order.side == BUY)
        fill = self.other.submit_market_order(SELL, 4, 2)
        self.assertEqual(fill.filled_quantity, 4)
        self.assertEqual(trader.get_order(bid.id).order.status, tc.OrderStatus.PARTIALLY_FILLED)
        trader.on_step(3)
        order = trader.get_order(bid.id).order
        self.assertEqual((order.status, order.filled_quantity), (tc.OrderStatus.CANCELLED, 4))
        portfolio = trader.get_portfolio()
        self.assertEqual((portfolio.position, portfolio.cash), (4, 99_608))
        self.assertEqual(self.quotes(), {BUY: (95, 10), SELL: (100, 10)})
        self.assertEqual(trader.get_exposure().reserved_cash, 950)
        self.assertEqual(trader.get_exposure().active_order_count, 2)

    def test_cancellation_failure_prevents_replacement(self):
        trader = self.provider()
        trader.on_step(1)
        with (
            patch.object(trader, "cancel_order", return_value=SimpleNamespace(success=False)) as cancel,
            patch.object(trader, "submit_limit_order") as submit,
            patch.object(trader, "get_market_snapshot") as observe,
        ):
            trader.on_step(2)
        self.assertEqual(cancel.call_count, 2)
        submit.assert_not_called()
        observe.assert_not_called()
        self.assertEqual(len(trader.get_active_orders()), 2)

    def test_rejected_quote_does_not_block_other_side_or_retry(self):
        limits = self.exchange.get_risk_limits()
        limits.max_long_position = 5
        self.exchange.set_risk_limits(limits)
        trader = self.provider()
        reports = []

        def submit(*args):
            report = self.gateway.submit_limit_order(*args)
            reports.append(report)
            return report

        with patch.object(trader, "submit_limit_order", side_effect=submit) as attempt:
            trader.on_step(1)
        self.assertEqual([call.args for call in attempt.call_args_list],
                         [(BUY, 98, 10, 1), (SELL, 102, 10, 1)])
        self.assertFalse(reports[0].accepted)
        self.assertEqual(reports[0].risk_reject_reason, tc.RiskRejectReason.LONG_POSITION_LIMIT)
        self.assertEqual(reports[1].status, tc.OrderStatus.RESTING)
        self.assertEqual(self.quotes(), {SELL: (102, 10)})

    def test_reproducible_refresh_and_submission_order(self):
        def trajectory():
            exchange = tc.Exchange(tc.RiskLimits(), 100)
            for trader_id in (1, 2):
                self.assertTrue(exchange.register_trader(trader_id, 100_000))
            trader = LiquidityProvider(1, exchange.create_gateway(1), seed=42)
            other = exchange.create_gateway(2)
            quotes = []
            for timestamp in range(1, 4):
                trader.on_step(timestamp)
                orders = sorted((item.order for item in trader.get_active_orders()),
                                key=lambda order: order.id)
                self.assertEqual([order.side for order in orders], [BUY, SELL])
                quotes.append([(order.id, order.price, order.quantity) for order in orders])
                self.assertEqual(other.submit_market_order(BUY, 1, timestamp).filled_quantity, 1)
            return quotes

        self.assertEqual(trajectory(), trajectory())


if __name__ == "__main__":
    unittest.main()
