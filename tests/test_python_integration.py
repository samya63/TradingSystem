import gc
import unittest
import weakref

import trading_core as tc


class TradingCoreTests(unittest.TestCase):
    def setUp(self):
        self.exchange = tc.Exchange(risk_limits=tc.RiskLimits(), initial_reference_price=100)
        self.assertTrue(self.exchange.register_trader(trader_id=1, initial_cash=10_000))
        self.assertTrue(self.exchange.register_trader(trader_id=2, initial_cash=20_000))
        self.buyer = self.exchange.create_gateway(trader_id=1)
        self.seller = self.exchange.create_gateway(trader_id=2)

    def test_import_registration_and_gateways(self):
        self.assertEqual(tc.__name__, "trading_core")
        self.assertIsInstance(self.buyer, tc.TradingGateway)
        self.assertEqual(self.exchange.trader_count(), 2)
        self.assertTrue(self.exchange.has_trader(1))
        self.assertFalse(self.exchange.register_trader(1, 999))
        self.assertFalse(self.exchange.register_trader(3, -1))
        with self.assertRaises(ValueError):
            self.exchange.create_gateway(3)
        with self.assertRaises(ValueError):
            tc.Exchange(tc.RiskLimits(), 0)
        with self.assertRaises(TypeError):
            tc.TradingGateway(self.exchange, 1)
        self.assertEqual(self.buyer.get_portfolio().cash, 10_000)
        self.assertEqual(self.seller.get_portfolio().cash, 20_000)

    def test_risk_limits_are_copied_and_rejections_are_reported(self):
        limits = self.exchange.get_risk_limits()
        limits.max_order_quantity = 3
        self.assertEqual(self.exchange.get_risk_limits().max_order_quantity, 100)
        self.exchange.set_risk_limits(limits)
        limits.max_order_quantity = 10

        report = self.buyer.submit_limit_order(tc.Side.BUY, 99, 4, 1)
        self.assertIsInstance(report, tc.ExecutionReport)
        self.assertFalse(report.accepted)
        self.assertEqual(report.status, tc.OrderStatus.REJECTED)
        self.assertEqual(report.reject_reason, tc.ExchangeRejectReason.RISK_REJECTED)
        self.assertEqual(report.risk_reject_reason, tc.RiskRejectReason.ORDER_QUANTITY_LIMIT)
        self.assertEqual(report.fills, [])
        self.assertTrue(self.buyer.get_order(report.order_id).is_terminal)
        self.assertEqual(self.buyer.get_active_orders(), [])

    def test_limit_and_market_orders_match_with_partial_fill(self):
        bid = self.buyer.submit_limit_order(side=tc.Side.BUY, price=100, quantity=10, timestamp=1)
        self.assertTrue(bid.accepted)
        self.assertEqual(bid.status, tc.OrderStatus.RESTING)
        order_before = self.buyer.get_order(bid.order_id)
        self.assertIsInstance(order_before, tc.OrderSnapshot)
        self.assertEqual(order_before.order.type, tc.OrderType.LIMIT)
        self.assertEqual(order_before.order.trader_id, 1)

        sale = self.seller.submit_market_order(side=tc.Side.SELL, quantity=4, timestamp=2)
        self.assertEqual(sale.status, tc.OrderStatus.FILLED)
        self.assertEqual((sale.filled_quantity, sale.remaining_quantity), (4, 0))
        self.assertEqual([(f.price, f.quantity, f.timestamp) for f in sale.fills], [(100, 4, 2)])
        self.assertEqual(self.seller.get_order(sale.order_id).order.type, tc.OrderType.MARKET)

        active = self.buyer.get_active_orders()
        self.assertEqual(len(active), 1)
        self.assertEqual(active[0].order.id, bid.order_id)
        self.assertEqual(active[0].order.status, tc.OrderStatus.PARTIALLY_FILLED)
        self.assertEqual(active[0].order.remaining_quantity, 6)
        self.assertEqual(active[0].order.filled_quantity, 4)
        self.assertEqual(active[0].average_execution_price, 100.0)
        self.assertEqual(active[0].executed_notional, 400)
        self.assertEqual(order_before.order.remaining_quantity, 10)

    def test_cancellation_and_exposure_reservations(self):
        bid = self.buyer.submit_limit_order(tc.Side.BUY, 100, 10, 1)
        ask = self.seller.submit_limit_order(tc.Side.SELL, 104, 3, 2)
        before = self.buyer.get_exposure()
        self.assertIsInstance(before, tc.ExposureSnapshot)
        self.assertEqual((before.outstanding_buy_quantity, before.reserved_cash), (10, 1000))
        self.assertEqual(before.active_order_count, 1)
        self.assertEqual(self.seller.get_exposure().outstanding_sell_quantity, 3)
        self.assertEqual(self.seller.get_exposure().reserved_cash, 0)

        self.seller.submit_market_order(tc.Side.SELL, 4, 3)
        partial = self.buyer.get_exposure()
        self.assertEqual((partial.outstanding_buy_quantity, partial.reserved_cash), (6, 600))
        self.assertEqual(before.reserved_cash, 1000)
        cancelled = self.buyer.cancel_order(bid.order_id)
        self.assertIsInstance(cancelled, tc.CancelResult)
        self.assertTrue(cancelled.success)
        self.assertEqual(cancelled.cancelled_quantity, 6)
        self.assertEqual(self.buyer.get_exposure().reserved_cash, 0)
        self.assertEqual(self.buyer.get_active_orders(), [])
        self.assertEqual(self.buyer.get_order(bid.order_id).order.status, tc.OrderStatus.CANCELLED)
        self.assertEqual(self.seller.get_active_orders()[0].order.id, ask.order_id)

    def test_portfolio_accounting(self):
        before = self.buyer.get_portfolio()
        self.seller.submit_limit_order(tc.Side.SELL, 100, 4, 1)
        purchase = self.buyer.submit_limit_order(tc.Side.BUY, 101, 4, 2)
        self.assertEqual(purchase.status, tc.OrderStatus.FILLED)
        self.assertEqual(purchase.fills[0].price, 100)
        after_buy = self.buyer.get_portfolio()
        self.assertIsInstance(after_buy, tc.PortfolioSnapshot)
        self.assertEqual((after_buy.cash, after_buy.position, after_buy.average_entry_price),
                         (9600, 4, 100))
        self.assertEqual((before.initial_cash, before.cash, before.position), (10_000, 10_000, 0))
        self.assertEqual((self.seller.get_portfolio().cash, self.seller.get_portfolio().position),
                         (20_400, -4))

        self.seller.submit_limit_order(tc.Side.BUY, 104, 2, 3)
        self.buyer.submit_market_order(tc.Side.SELL, 2, 4)
        reduced = self.buyer.get_portfolio()
        self.assertEqual((reduced.cash, reduced.position, reduced.realized_pnl), (9808, 2, 8))
        with self.assertRaises(AttributeError):
            reduced.cash = 0

    def test_market_snapshots_and_none_conversion(self):
        empty = self.buyer.get_market_snapshot(timestamp=1, depth=2)
        self.assertIsInstance(empty, tc.MarketSnapshot)
        self.assertIsNone(empty.best_bid)
        self.assertIsNone(empty.best_ask)
        self.assertIsNone(empty.spread)
        self.assertIsNone(empty.mid_price)
        self.assertIsNone(empty.imbalance)
        self.assertIsNone(empty.last_trade_price)
        self.assertEqual(empty.bids, [])

        self.buyer.submit_limit_order(tc.Side.BUY, 99, 6, 2)
        self.seller.submit_limit_order(tc.Side.SELL, 102, 4, 3)
        snapshot = self.seller.get_market_snapshot(4, 1)
        self.assertEqual((snapshot.best_bid, snapshot.best_ask, snapshot.spread), (99, 102, 3))
        self.assertEqual((snapshot.mid_price, snapshot.timestamp), (100.5, 4))
        self.assertAlmostEqual(snapshot.imbalance, 0.2)
        self.assertIsInstance(snapshot.bids[0], tc.PriceLevel)
        self.assertEqual([(level.price, level.quantity) for level in snapshot.asks], [(102, 4)])
        snapshot.bids.clear()
        self.assertEqual(len(snapshot.bids), 1)
        with self.assertRaises(AttributeError):
            snapshot.asks[0].price = 1

        self.buyer.submit_market_order(tc.Side.BUY, 4, 5)
        later = self.seller.get_market_snapshot(6, 0)
        self.assertEqual(later.last_trade_price, 102)
        self.assertIsNone(later.best_ask)
        self.assertEqual(snapshot.best_ask, 102)

    def test_foreign_order_authorization(self):
        bid = self.buyer.submit_limit_order(tc.Side.BUY, 99, 6, 1)
        self.assertIsNone(self.seller.get_order(bid.order_id))
        self.assertIsNone(self.seller.get_order(999))
        self.assertEqual(self.seller.get_active_orders(), [])
        foreign = self.seller.cancel_order(bid.order_id)
        missing = self.seller.cancel_order(999)
        self.assertFalse(foreign.success)
        self.assertEqual(foreign.cancelled_quantity, 0)
        self.assertEqual(foreign.reject_reason, missing.reject_reason)
        self.assertEqual(foreign.reject_reason, tc.ExchangeRejectReason.ORDER_NOT_FOUND)
        self.assertTrue(self.buyer.get_order(bid.order_id).is_active)
        self.assertEqual(self.buyer.get_exposure().reserved_cash, 594)

        for name in ("exchange", "get_exchange", "register_trader", "create_gateway",
                     "get_risk_limits", "set_risk_limits"):
            self.assertFalse(hasattr(self.seller, name), name)
        with self.assertRaises(TypeError):
            self.seller.submit_limit_order(tc.Side.BUY, 99, 1, 2, trader_id=1)
        with self.assertRaises(TypeError):
            self.seller.get_portfolio(1)
        with self.assertRaises(TypeError):
            self.seller.get_exposure(1)

    def test_report_contains_only_sanitized_fills(self):
        first = self.seller.submit_limit_order(tc.Side.SELL, 101, 2, 1)
        self.assertTrue(self.exchange.register_trader(3, 30_000))
        other_seller = self.exchange.create_gateway(3)
        second = other_seller.submit_limit_order(tc.Side.SELL, 102, 1, 2)
        report = self.buyer.submit_market_order(tc.Side.BUY, 5, 3)
        self.assertEqual(report.status, tc.OrderStatus.CANCELLED)
        self.assertEqual((report.filled_quantity, report.remaining_quantity), (3, 2))
        self.assertEqual([(fill.price, fill.quantity) for fill in report.fills], [(101, 2), (102, 1)])
        self.assertFalse(hasattr(report, "trades"))
        self.assertFalse(hasattr(report, "trader_id"))
        for fill in report.fills:
            self.assertIsInstance(fill, tc.ExecutionFill)
            self.assertEqual({name for name in dir(fill) if not name.startswith("_")},
                             {"price", "quantity", "timestamp"})
        self.assertIsNone(self.buyer.get_order(first.order_id))
        self.assertIsNone(self.buyer.get_order(second.order_id))
        self.assertIsNone(self.seller.get_order(report.order_id))

    def test_gateway_keeps_exchange_alive_and_snapshots_survive_both(self):
        exchange_ref = weakref.ref(self.exchange)
        del self.exchange
        gc.collect()
        self.assertIsNotNone(exchange_ref())

        bid = self.buyer.submit_limit_order(tc.Side.BUY, 100, 5, 1)
        del self.buyer
        gc.collect()
        self.assertIsNotNone(exchange_ref())
        trade = self.seller.submit_market_order(tc.Side.SELL, 2, 2)
        snapshot = self.seller.get_market_snapshot(3, 1)
        self.assertEqual(snapshot.last_trade_price, 100)
        self.assertTrue(bid.accepted)
        del self.seller
        gc.collect()
        self.assertIsNone(exchange_ref())
        self.assertEqual(snapshot.bids[0].quantity, 3)
        self.assertEqual(trade.fills[0].quantity, 2)


if __name__ == "__main__":
    unittest.main()
