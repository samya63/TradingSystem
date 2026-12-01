#include "market_data.hpp"
#include "exchange.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace trading;

namespace
{
    void registerTrader(Exchange& exchange, TraderId trader, Cash cash = 10000)
    {
        const bool registered = exchange.registerTrader(trader, cash);
        assert(registered);
    }

    OrderId rest(Exchange& exchange, TraderId trader, Side side, Price price,
                 Quantity quantity)
    {
        const auto report = exchange.submitOrder(
            {trader, side, OrderType::LIMIT, price, quantity}, 1);
        assert(report.accepted);
        assert(report.status == OrderStatus::RESTING);
        return report.order_id;
    }

    void assertLevel(const PriceLevel& level, Price price, Quantity quantity)
    {
        assert(level.price == price);
        assert(level.quantity == quantity);
    }

    void testEmptyBook()
    {
        const Exchange exchange(RiskLimits{}, 100);
        const auto snapshot = MarketData::snapshot(exchange, 42, 5);

        assert(snapshot.timestamp == 42);
        assert(!snapshot.best_bid && !snapshot.best_ask);
        assert(!snapshot.spread && !snapshot.mid_price);
        assert(snapshot.bids.empty() && snapshot.asks.empty());
        assert(!snapshot.imbalance && !snapshot.last_trade_price);
    }

    void testOneSidedBooks()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);

        const auto bid_id = rest(exchange, 1, Side::BUY, 99, 5);
        const auto bid_only = MarketData::snapshot(exchange, 2, 3);
        assert(bid_only.best_bid == 99 && !bid_only.best_ask);
        assert(!bid_only.spread && !bid_only.mid_price);
        assert(bid_only.bids.size() == 1 && bid_only.asks.empty());
        assertLevel(bid_only.bids.front(), 99, 5);
        assert(bid_only.imbalance == 1.0);

        const auto cancellation = exchange.cancelOrder(1, bid_id);
        assert(cancellation.success);
        rest(exchange, 1, Side::SELL, 101, 8);
        const auto ask_only = MarketData::snapshot(exchange, 3, 3);
        assert(!ask_only.best_bid && ask_only.best_ask == 101);
        assert(!ask_only.spread && !ask_only.mid_price);
        assert(ask_only.bids.empty() && ask_only.asks.size() == 1);
        assertLevel(ask_only.asks.front(), 101, 8);
        assert(ask_only.imbalance == -1.0);
    }

    void testDepthAndImbalance()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        rest(exchange, 1, Side::BUY, 98, 6);
        rest(exchange, 1, Side::BUY, 100, 4);
        rest(exchange, 2, Side::BUY, 100, 6);
        rest(exchange, 2, Side::SELL, 103, 12);
        rest(exchange, 1, Side::SELL, 101, 4);

        const auto top = MarketData::snapshot(exchange, 5, 1);
        assert(top.best_bid == 100 && top.best_ask == 101);
        assert(top.spread == 1 && top.mid_price == 100.5L);
        assert(top.bids.size() == 1 && top.asks.size() == 1);
        assertLevel(top.bids.front(), 100, 10);
        assertLevel(top.asks.front(), 101, 4);
        assert(top.imbalance && std::abs(*top.imbalance - 3.0 / 7.0) < 1e-12);
        assert(!top.last_trade_price);

        const auto full = MarketData::snapshot(exchange, 6, 10);
        assert(full.bids.size() == 2 && full.asks.size() == 2);
        assertLevel(full.bids[0], 100, 10);
        assertLevel(full.bids[1], 98, 6);
        assertLevel(full.asks[0], 101, 4);
        assertLevel(full.asks[1], 103, 12);
        assert(full.imbalance == 0.0);
    }

    void testTradeAndCancellation()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        rest(exchange, 1, Side::SELL, 101, 8);
        const auto second_ask = rest(exchange, 1, Side::SELL, 102, 6);
        const auto before = MarketData::snapshot(exchange, 2, 2);

        const auto fill = exchange.submitOrder(
            {2, Side::BUY, OrderType::MARKET, 0, 10}, 3);
        assert(fill.status == OrderStatus::FILLED && fill.trades.size() == 2);

        const auto after_fill = MarketData::snapshot(exchange, 4, 2);
        assert(after_fill.best_ask == 102 && after_fill.last_trade_price == 102);
        assert(after_fill.bids.empty() && after_fill.asks.size() == 1);
        assertLevel(after_fill.asks.front(), 102, 4);

        const auto cancellation = exchange.cancelOrder(1, second_ask);
        assert(cancellation.success && cancellation.cancelled_quantity == 4);
        const auto after_cancel = MarketData::snapshot(exchange, 5, 2);
        assert(!after_cancel.best_ask && after_cancel.asks.empty());
        assert(!after_cancel.imbalance && after_cancel.last_trade_price == 102);

        assert(before.timestamp == 2 && !before.last_trade_price);
        assert(before.asks.size() == 2);
        assertLevel(before.asks[0], 101, 8);
        assertLevel(before.asks[1], 102, 6);
    }

    void testZeroDepth()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        rest(exchange, 1, Side::BUY, 98, 1);
        rest(exchange, 1, Side::SELL, 101, 1);

        const auto snapshot = MarketData::snapshot(exchange, 9, 0);
        assert(snapshot.best_bid == 98 && snapshot.best_ask == 101);
        assert(snapshot.spread == 3 && snapshot.mid_price == 99.5L);
        assert(snapshot.bids.empty() && snapshot.asks.empty());
        assert(!snapshot.imbalance && snapshot.timestamp == 9);
    }

    void testLargePrices()
    {
        RiskLimits limits;
        const auto max_price = std::numeric_limits<Price>::max();
        limits.max_order_notional = max_price;
        Exchange exchange(limits, max_price);
        registerTrader(exchange, 1, max_price);
        rest(exchange, 1, Side::BUY, max_price - 1, 1);
        rest(exchange, 1, Side::SELL, max_price, 1);

        const auto snapshot = MarketData::snapshot(exchange, 2, 1);
        assert(snapshot.spread == 1);
        assert(snapshot.mid_price == static_cast<long double>(max_price) - 0.5L);
    }

    void testLargeVolumes()
    {
        RiskLimits limits;
        const auto max_quantity = std::numeric_limits<Quantity>::max();
        limits.max_order_quantity = max_quantity;
        limits.max_short_position = max_quantity;
        limits.max_order_notional = max_quantity;
        limits.max_price_deviation = 1.0;
        Exchange exchange(limits, 1);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        rest(exchange, 1, Side::SELL, 1, max_quantity);
        rest(exchange, 2, Side::SELL, 2, max_quantity / 2);

        const auto snapshot = MarketData::snapshot(exchange, 2, 2);
        assert(snapshot.asks.size() == 2 && snapshot.imbalance == -1.0);
        assertLevel(snapshot.asks.front(), 1, max_quantity);

        rest(exchange, 2, Side::SELL, 1, 1);
        bool overflow = false;
        try
        {
            MarketData::snapshot(exchange, 3, 1);
        }
        catch(const std::overflow_error&)
        {
            overflow = true;
        }
        assert(overflow);
    }
}

int main()
{
    testEmptyBook();
    testOneSidedBooks();
    testDepthAndImbalance();
    testTradeAndCancellation();
    testZeroDepth();
    testLargePrices();
    testLargeVolumes();

    std::cout << "All 7 MarketData tests passed!\n";
}
