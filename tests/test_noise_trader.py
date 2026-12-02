import unittest
from types import SimpleNamespace
from unittest.mock import patch

import trading_core as tc
from agents import NoiseTrader
from agents.noise_trader import NoiseTrader as DirectNoiseTrader


class NoiseTraderPricingTests(unittest.TestCase):
    def setUp(self):
        exchange = tc.Exchange(tc.RiskLimits(), 100)
        self.assertTrue(exchange.register_trader(1, 100_000))
        self.trader = NoiseTrader(1, exchange.create_gateway(1), seed=42)

    def limit_prices(self, *, bid=None, ask=None, mid=None, last=None, offset=0):
        snapshot = SimpleNamespace(
            best_bid=bid, best_ask=ask, mid_price=mid, last_trade_price=last,
        )
        with (
            patch.object(self.trader, "get_market_snapshot", return_value=snapshot),
            patch.object(self.trader._rng, "randint", return_value=offset) as draw,
        ):
            buy = self.trader._get_limit_price(tc.Side.BUY, 1)
            sell = self.trader._get_limit_price(tc.Side.SELL, 1)
        self.assertEqual([call.args for call in draw.call_args_list], [(0, 5), (0, 5)])
        return buy, sell

    def test_empty_book_uses_reference_or_last_trade(self):
        self.assertEqual(self.limit_prices(), (100, 100))
        self.assertEqual(self.limit_prices(last=96, offset=5), (91, 101))

    def test_two_sided_book_uses_own_side_quote_and_offset(self):
        self.assertEqual(self.limit_prices(bid=99, ask=102, mid=100.5, last=85), (99, 102))
        self.assertEqual(self.limit_prices(bid=99, ask=102, mid=100.5, last=85, offset=5),
                         (94, 107))

    def test_one_sided_book_falls_back_to_available_quote(self):
        self.assertEqual(self.limit_prices(bid=99), (99, 100))
        self.assertEqual(self.limit_prices(ask=102), (101, 102))

    def test_last_trade_takes_priority_over_opposite_side_quote(self):
        self.assertEqual(self.limit_prices(ask=102, last=96, offset=2), (94, 104))
        self.assertEqual(self.limit_prices(bid=99, last=106, offset=2), (97, 108))

    def test_nonpositive_buy_candidate_clamps_to_one(self):
        self.assertEqual(self.limit_prices(bid=2, ask=4, mid=3.0, offset=5), (1, 9))
        self.assertEqual(self.limit_prices(ask=2, offset=5), (1, 7))

    def test_best_ask_at_one_leaves_no_passive_buy(self):
        self.assertEqual(self.limit_prices(ask=1), (None, 1))

    def test_stale_last_trade_cannot_cross_opposite_quote(self):
        self.assertEqual(self.limit_prices(ask=101, last=110, offset=2), (100, 103))
        self.assertEqual(self.limit_prices(bid=99, last=90, offset=2), (97, 100))

    def test_on_step_skips_submission_when_no_passive_buy_exists(self):
        snapshot = SimpleNamespace(mid_price=None, last_trade_price=None,
                                   best_bid=None, best_ask=1)
        with (
            patch.object(self.trader, "get_market_snapshot", return_value=snapshot),
            patch.object(self.trader._rng, "choices", return_value=[2]),
            patch.object(self.trader, "submit_limit_order") as submit,
        ):
            self.trader.on_step(7)
        submit.assert_not_called()

    def test_on_step_submits_one_valid_limit_order(self):
        for action, side, price in [(2, tc.Side.BUY, 95), (3, tc.Side.SELL, 105)]:
            with self.subTest(side=side):
                with (
                    patch.object(self.trader._rng, "choices", return_value=[action]),
                    patch.object(self.trader._rng, "randint", side_effect=[3, 5]),
                    patch.object(self.trader, "submit_limit_order") as submit,
                ):
                    self.trader.on_step(7)
                submit.assert_called_once_with(side, price, 3, 7)


class NoiseTraderTests(unittest.TestCase):
    def setUp(self):
        self.exchange = tc.Exchange(tc.RiskLimits(), 100)
        for trader_id in (1, 2):
            self.assertTrue(self.exchange.register_trader(trader_id, 100_000))
        self.gateway = self.exchange.create_gateway(1)
        self.other = self.exchange.create_gateway(2)

    def trader_for(self, action, **kwargs):
        weights = [int(index == action) for index in range(6)]
        return NoiseTrader(1, self.gateway, action_weights=weights, seed=42, **kwargs)

    def rest_order(self, price=99, quantity=3, gateway=None):
        gateway = self.gateway if gateway is None else gateway
        report = gateway.submit_limit_order(tc.Side.BUY, price, quantity, 1)
        self.assertEqual(report.status, tc.OrderStatus.RESTING)
        return report.order_id

    def test_package_export(self):
        self.assertIs(NoiseTrader, DirectNoiseTrader)

    def test_market_actions(self):
        for action, side, opposite in (
            (0, tc.Side.BUY, tc.Side.SELL),
            (1, tc.Side.SELL, tc.Side.BUY),
        ):
            with self.subTest(action=action):
                trader = self.trader_for(action, min_quantity=2, max_quantity=2)
                quote = self.other.submit_limit_order(opposite, 100, 2, 1)
                self.assertEqual(quote.status, tc.OrderStatus.RESTING)
                with patch.object(trader, "submit_market_order",
                                  wraps=trader.submit_market_order) as submit:
                    trader.on_step(2)
                submit.assert_called_once_with(side, 2, 2)
                self.assertEqual(self.other.get_order(quote.order_id).order.status,
                                 tc.OrderStatus.FILLED)

    def test_limit_actions(self):
        for action, side, price in ((2, tc.Side.BUY, 99), (3, tc.Side.SELL, 101)):
            with self.subTest(action=action):
                exchange = tc.Exchange(tc.RiskLimits(), 100)
                self.assertTrue(exchange.register_trader(1, 100_000))
                weights = [int(index == action) for index in range(6)]
                trader = NoiseTrader(1, exchange.create_gateway(1), reference_price=price,
                                     max_price_offset=0, min_quantity=2, max_quantity=2,
                                     action_weights=weights, seed=42)
                with patch.object(trader, "submit_limit_order",
                                  wraps=trader.submit_limit_order) as submit:
                    trader.on_step(2)
                submit.assert_called_once_with(side, price, 2, 2)
                order, = trader.get_active_orders()
                self.assertEqual((order.order.side, order.order.price), (side, price))

    def test_cancel_with_no_orders(self):
        trader = self.trader_for(4)
        with patch.object(trader, "cancel_order") as cancel:
            trader.on_step(2)
        cancel.assert_not_called()

    def test_cancel_only_own_order(self):
        trader = self.trader_for(4)
        own_id = self.rest_order()
        other_id = self.rest_order(gateway=self.other)
        trader.on_step(2)
        self.assertEqual(self.gateway.get_order(own_id).order.status, tc.OrderStatus.CANCELLED)
        self.assertTrue(self.other.get_order(other_id).is_active)

    def test_cancel_selects_same_id_from_different_snapshot_orders(self):
        first, second = self.trader_for(4), self.trader_for(4)
        order_ids = {self.rest_order(price) for price in (99, 98, 97)}
        orders = sorted(self.gateway.get_active_orders(), key=lambda item: item.order.id)
        with (
            patch.object(second, "get_active_orders", return_value=orders[::-1]),
            patch.object(second, "cancel_order") as replay_cancel,
            patch.object(first, "get_active_orders", return_value=orders),
            patch.object(first, "cancel_order", wraps=first.cancel_order) as cancel,
        ):
            first.on_step(2)
            second.on_step(2)
        cancel.assert_called_once()
        selected_id, = cancel.call_args.args
        replay_cancel.assert_called_once_with(selected_id)
        self.assertEqual({item.order.id for item in self.gateway.get_active_orders()},
                         order_ids - {selected_id})

    def test_cancel_partially_filled_order(self):
        trader = self.trader_for(4)
        order_id = self.rest_order(quantity=3)
        report = self.other.submit_market_order(tc.Side.SELL, 1, 2)
        self.assertEqual(report.filled_quantity, 1)
        self.assertEqual(self.gateway.get_order(order_id).order.status,
                         tc.OrderStatus.PARTIALLY_FILLED)
        trader.on_step(3)
        order = self.gateway.get_order(order_id).order
        self.assertEqual(order.status, tc.OrderStatus.CANCELLED)
        self.assertEqual(order.filled_quantity, 1)
        self.assertEqual(self.gateway.get_portfolio().position, 1)
        self.assertEqual(self.gateway.get_exposure().reserved_cash, 0)

    def test_idle_leaves_active_orders_untouched(self):
        trader = self.trader_for(5)
        order_id = self.rest_order()
        with (
            patch.object(trader, "submit_market_order") as market,
            patch.object(trader, "submit_limit_order") as limit,
            patch.object(trader, "cancel_order") as cancel,
        ):
            trader.on_step(2)
        for operation in (market, limit, cancel):
            operation.assert_not_called()
        self.assertTrue(self.gateway.get_order(order_id).is_active)

    def test_seeded_exchange_trajectory_replays(self):
        def trajectory():
            exchange = tc.Exchange(tc.RiskLimits(), 100)
            self.assertTrue(exchange.register_trader(1, 100_000))
            trader = NoiseTrader(1, exchange.create_gateway(1), seed=123)
            states = []
            for timestamp in range(1, 51):
                trader.on_step(timestamp)
                states.append(sorted(
                    (item.order.id, item.order.side.name, item.order.price,
                     item.order.remaining_quantity)
                    for item in trader.get_active_orders()
                ))
            return states

        first = trajectory()
        self.assertTrue(any(first))
        self.assertEqual(first, trajectory())

    def test_rng_and_weights_are_independent(self):
        weights = [0, 0, 1, 0, 0, 0]
        first = NoiseTrader(1, self.gateway, action_weights=weights, seed=42)
        second = NoiseTrader(2, self.other, action_weights=weights, seed=42)
        weights[2] = 0
        self.assertEqual(first._action_weights[2], 1)
        first._action_weights[2] = 2
        self.assertEqual(second._action_weights[2], 1)
        before = second._rng.getstate()
        first.on_step(1)
        self.assertEqual(second._rng.getstate(), before)
        self.assertNotEqual(first._rng.getstate(), before)

    def test_risk_rejection_is_not_retried(self):
        limits = tc.RiskLimits()
        limits.max_order_quantity = 1
        self.exchange.set_risk_limits(limits)
        trader = self.trader_for(2, min_quantity=2, max_quantity=2)
        reports = []

        def submit(*args):
            reports.append(self.gateway.submit_limit_order(*args))

        with patch.object(trader, "submit_limit_order", side_effect=submit) as attempt:
            trader.on_step(1)
        attempt.assert_called_once()
        self.assertFalse(reports[0].accepted)
        self.assertEqual(reports[0].risk_reject_reason, tc.RiskRejectReason.ORDER_QUANTITY_LIMIT)
        self.assertEqual(self.gateway.get_active_orders(), [])

    def test_constructor_rejects_invalid_types(self):
        for field in ("trader_id", "reference_price", "min_quantity", "max_quantity",
                      "max_price_offset"):
            for value in (True, False, 2.5, "2", None):
                with self.subTest(field=field, value=value), self.assertRaises(TypeError):
                    NoiseTrader(**({"trader_id": 1, "gateway": self.gateway} | {field: value}))
        for kwargs in ({"gateway": object()}, {"seed": object()}, {"seed": True}):
            with self.subTest(kwargs=kwargs), self.assertRaises(TypeError):
                NoiseTrader(**({"trader_id": 1, "gateway": self.gateway} | kwargs))

    def test_constructor_rejects_invalid_ranges(self):
        for kwargs in (
            {"trader_id": -1}, {"trader_id": 2**64}, {"reference_price": 0},
            {"min_quantity": 0}, {"min_quantity": 3, "max_quantity": 2},
            {"max_price_offset": -1}, {"seed": float("nan")}, {"seed": float("inf")},
        ):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                NoiseTrader(**({"trader_id": 1, "gateway": self.gateway} | kwargs))

    def test_constructor_rejects_invalid_weight_containers_and_elements(self):
        for weights in ("111111", b"111111", bytearray(b"111111"), {1: 1},
                        {0, 1, 2, 3, 4, 5}, iter([1] * 6), 42,
                        [False, 1, 1, 1, 1, 1], ["1", 1, 1, 1, 1, 1],
                        [None, 1, 1, 1, 1, 1]):
            with self.subTest(weights=weights), self.assertRaises(TypeError):
                NoiseTrader(1, self.gateway, action_weights=weights)

    def test_constructor_checks_weight_count_values_and_sum(self):
        for weights in ([], [1] * 5, [1] * 7, [0] * 6, [-1, 1, 1, 1, 1, 1],
                        [float("nan")] * 6, [float("inf")] * 6,
                        [float("-inf")] * 6, [1e308] * 6, [10**500] * 6):
            with self.subTest(weights=weights), self.assertRaises(ValueError):
                NoiseTrader(1, self.gateway, action_weights=weights)
        trader = NoiseTrader(1, self.gateway, action_weights=(0, 0, 0, 0, 0, 0.5))
        trader.on_step(1)
        self.assertEqual(trader.get_active_orders(), [])


if __name__ == "__main__":
    unittest.main()
