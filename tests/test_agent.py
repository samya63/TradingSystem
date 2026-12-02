import random
import unittest
from unittest.mock import patch

import trading_core as tc
from agents import Agent
from agents.agent import Agent as DirectAgent


class DummyAgent(Agent):
    def on_step(self, timestamp: int) -> None:
        pass


class AgentTests(unittest.TestCase):
    def setUp(self):
        self.exchange = tc.Exchange(tc.RiskLimits(), 100)
        self.assertTrue(self.exchange.register_trader(1, 10_000))
        self.assertTrue(self.exchange.register_trader(2, 20_000))
        self.buyer_gateway = self.exchange.create_gateway(1)
        self.seller_gateway = self.exchange.create_gateway(2)
        self.buyer = DummyAgent(1, self.buyer_gateway, seed=42)
        self.seller = DummyAgent(2, self.seller_gateway, seed=42)

    def test_initialization_and_step(self):
        self.assertIs(Agent, DirectAgent)
        with self.assertRaises(TypeError):
            Agent(1, self.buyer_gateway)
        self.assertEqual(self.buyer.get_trader_id(), 1)
        self.assertEqual(self.seller.get_trader_id(), 2)
        self.assertIsNone(self.buyer.on_step(3))
        self.assertEqual(self.buyer.get_active_orders(), [])
        self.assertEqual(self.exchange.trader_count(), 2)

    def test_constructor_validation_and_uint64_endpoints(self):
        for trader_id in (-1, 2**64):
            with self.subTest(trader_id=trader_id):
                with self.assertRaisesRegex(ValueError, "trader_id"):
                    DummyAgent(trader_id, self.buyer_gateway)
        with self.assertRaisesRegex(TypeError, "trader_id"):
            DummyAgent("1", self.buyer_gateway)
        for invalid_gateway in (None, object(), self.exchange):
            with self.subTest(gateway=invalid_gateway):
                with self.assertRaisesRegex(TypeError, "gateway"):
                    DummyAgent(1, invalid_gateway)
        with self.assertRaises(TypeError):
            DummyAgent(1, self.buyer_gateway, seed=object())

        for trader_id in (0, 2**64 - 1):
            with self.subTest(trader_id=trader_id):
                self.assertTrue(self.exchange.register_trader(trader_id, 500))
                agent = DummyAgent(trader_id, self.exchange.create_gateway(trader_id))
                self.assertEqual(agent.get_trader_id(), trader_id)
                self.assertEqual(agent.get_portfolio().cash, 500)

    def test_seed_types_are_checked_before_initializing_random(self):
        with patch("_random_seed.random.Random") as rng:
            for seed in (object(), (1,), frozenset({1}), []):
                with self.subTest(seed=seed), self.assertRaisesRegex(TypeError, "seed"):
                    DummyAgent(1, self.buyer_gateway, seed=seed)
            rng.assert_not_called()

    def test_supported_seeds_preserve_random_sequences(self):
        for seed in (42, -17, True, 2.5, float("inf"), "seed", b"seed", bytearray(b"seed")):
            with self.subTest(seed=seed):
                agent = DummyAgent(1, self.buyer_gateway, seed=seed)
                expected_seed = bytes(seed) if isinstance(seed, bytearray) else seed
                self.assertEqual(agent._rng.getstate(), random.Random(expected_seed).getstate())

    def test_limit_order_lookup_and_individual_cancellation(self):
        bid = self.buyer.submit_limit_order(side=tc.Side.BUY, price=99, quantity=5, timestamp=7)
        self.assertIsInstance(bid, tc.ExecutionReport)
        self.assertTrue(bid.accepted)
        self.assertEqual(bid.status, tc.OrderStatus.RESTING)
        order = self.buyer.get_order(bid.order_id)
        self.assertIsInstance(order, tc.OrderSnapshot)
        self.assertEqual((order.order.id, order.order.timestamp), (bid.order_id, 7))
        self.assertEqual([item.order.id for item in self.buyer.get_active_orders()], [bid.order_id])
        exposure = self.buyer.get_exposure()
        self.assertIsInstance(exposure, tc.ExposureSnapshot)
        self.assertEqual((exposure.outstanding_buy_quantity, exposure.reserved_cash), (5, 495))

        result = self.buyer.cancel_order(bid.order_id)
        self.assertIsInstance(result, tc.CancelResult)
        self.assertTrue(result.success)
        self.assertEqual(result.cancelled_quantity, 5)
        self.assertEqual(self.buyer.get_order(bid.order_id).order.status, tc.OrderStatus.CANCELLED)
        self.assertEqual(self.buyer.get_active_orders(), [])
        self.assertEqual(self.buyer.get_exposure().reserved_cash, 0)

    def test_market_order_updates_both_portfolios(self):
        bid = self.buyer.submit_limit_order(tc.Side.BUY, 100, 10, 1)
        report = self.seller.submit_market_order(side=tc.Side.SELL, quantity=4, timestamp=2)
        self.assertEqual(report.status, tc.OrderStatus.FILLED)
        self.assertEqual([(fill.price, fill.quantity) for fill in report.fills], [(100, 4)])
        partial = self.buyer.get_order(bid.order_id)
        self.assertEqual(partial.order.status, tc.OrderStatus.PARTIALLY_FILLED)
        self.assertEqual(partial.order.remaining_quantity, 6)
        self.assertEqual(self.buyer.get_exposure().reserved_cash, 600)

        buyer = self.buyer.get_portfolio()
        seller = self.seller.get_portfolio()
        self.assertIsInstance(buyer, tc.PortfolioSnapshot)
        self.assertEqual((buyer.cash, buyer.position), (9600, 4))
        self.assertEqual((seller.cash, seller.position), (20_400, -4))

    def test_risk_rejection_is_preserved(self):
        rejected = self.buyer.submit_limit_order(tc.Side.BUY, 99, 0, 1)
        self.assertIsInstance(rejected, tc.ExecutionReport)
        self.assertFalse(rejected.accepted)
        self.assertEqual(rejected.status, tc.OrderStatus.REJECTED)
        self.assertEqual(rejected.reject_reason, tc.ExchangeRejectReason.RISK_REJECTED)
        self.assertEqual(rejected.risk_reject_reason, tc.RiskRejectReason.INVALID_ORDER)

    def test_shared_market_snapshot_and_depth(self):
        for timestamp, price in enumerate(range(99, 93, -1), start=1):
            self.buyer.submit_limit_order(tc.Side.BUY, price, 1, timestamp)
        self.seller.submit_limit_order(tc.Side.SELL, 101, 2, 7)
        buyer_market = self.buyer.get_market_snapshot(timestamp=8)
        seller_market = self.seller.get_market_snapshot(timestamp=8, depth=5)
        self.assertIsInstance(buyer_market, tc.MarketSnapshot)
        self.assertEqual((buyer_market.timestamp, buyer_market.mid_price), (8, 100.0))
        self.assertEqual((buyer_market.best_bid, buyer_market.best_ask),
                         (seller_market.best_bid, seller_market.best_ask))
        self.assertEqual([level.price for level in buyer_market.bids], [99, 98, 97, 96, 95])
        self.assertEqual([level.price for level in seller_market.bids], [99, 98, 97, 96, 95])
        self.assertEqual(len(self.seller.get_market_snapshot(8, depth=1).bids), 1)

    def test_trader_information_isolation(self):
        bid = self.buyer.submit_limit_order(tc.Side.BUY, 99, 5, 1)
        ask = self.seller.submit_limit_order(tc.Side.SELL, 101, 2, 2)
        self.assertEqual([item.order.id for item in self.buyer.get_active_orders()], [bid.order_id])
        self.assertEqual([item.order.id for item in self.seller.get_active_orders()], [ask.order_id])
        self.assertIsNone(self.buyer.get_order(ask.order_id))
        self.assertIsNone(self.seller.get_order(bid.order_id))
        result = self.seller.cancel_order(bid.order_id)
        self.assertFalse(result.success)
        self.assertEqual(result.reject_reason, tc.ExchangeRejectReason.ORDER_NOT_FOUND)
        self.assertTrue(self.buyer.get_order(bid.order_id).is_active)
        self.assertEqual(self.buyer.get_portfolio().cash, 10_000)
        self.assertEqual(self.seller.get_portfolio().cash, 20_000)

    def test_bulk_cancellation_only_affects_own_orders(self):
        self.assertEqual(self.buyer.cancel_all_orders(), [])
        first = self.buyer.submit_limit_order(tc.Side.BUY, 99, 3, 1)
        second = self.buyer.submit_limit_order(tc.Side.BUY, 98, 5, 2)
        other = self.seller.submit_limit_order(tc.Side.SELL, 101, 2, 3)
        results = self.buyer.cancel_all_orders()

        self.assertEqual(len(results), 2)
        self.assertTrue(all(result.success for result in results))
        self.assertEqual({result.order_id: result.cancelled_quantity for result in results},
                         {first.order_id: 3, second.order_id: 5})
        self.assertEqual(self.buyer.get_active_orders(), [])
        self.assertEqual(self.buyer.get_exposure().reserved_cash, 0)
        self.assertTrue(self.seller.get_order(other.order_id).is_active)

    def test_bulk_cancellation_keeps_failures_and_continues(self):
        first = self.buyer.submit_limit_order(tc.Side.BUY, 99, 3, 1)
        second = self.buyer.submit_limit_order(tc.Side.BUY, 98, 5, 2)
        stale_orders = [self.buyer.get_order(first.order_id), self.buyer.get_order(second.order_id)]
        self.assertTrue(self.buyer.cancel_order(first.order_id).success)

        with patch.object(self.buyer, "get_active_orders", return_value=stale_orders) as get_orders:
            results = self.buyer.cancel_all_orders()
        get_orders.assert_called_once_with()
        self.assertEqual([result.order_id for result in results], [first.order_id, second.order_id])
        self.assertFalse(results[0].success)
        self.assertEqual(results[0].reject_reason, tc.ExchangeRejectReason.ORDER_NOT_ACTIVE)
        self.assertTrue(results[1].success)
        self.assertEqual(self.buyer.get_active_orders(), [])

    def test_independent_rngs_preserve_global_state(self):
        global_state = random.getstate()
        self.assertIsNot(self.buyer._rng, self.seller._rng)
        buyer_draws = [self.buyer._rng.random() for _ in range(5)]
        seller_draws = [self.seller._rng.random() for _ in range(5)]
        self.assertEqual(buyer_draws, seller_draws)
        self.assertEqual(random.getstate(), global_state)


if __name__ == "__main__":
    unittest.main()
