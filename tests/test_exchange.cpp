#include "exchange.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace trading;

// ========================================================
// Helpers
// ========================================================

RiskLimits makeLimits()
{
    RiskLimits limits{};

    limits.max_order_quantity = 10000;
    limits.max_long_position = 10000;
    limits.max_short_position = 10000;
    limits.max_order_notional = 10000000;
    limits.max_price_deviation = 0.50;
    limits.enforce_cash_limit = true;

    return limits;
}

void registerTrader(Exchange& ex, TraderId id,
                    Cash cash = 100000)
{
    bool success = ex.registerTrader(id, cash);
    assert(success);
}

ExecutionReport buy(Exchange& ex, TraderId id,
                    Price price, Quantity qty,
                    Timestamp ts = 1)
{
    return ex.submitOrder(
        {id, Side::BUY, OrderType::LIMIT, price, qty},
        ts
    );
}

ExecutionReport sell(Exchange& ex, TraderId id,
                     Price price, Quantity qty,
                     Timestamp ts = 1)
{
    return ex.submitOrder(
        {id, Side::SELL, OrderType::LIMIT, price, qty},
        ts
    );
}

ExecutionReport marketBuy(Exchange& ex, TraderId id,
                          Quantity qty, Timestamp ts = 1)
{
    return ex.submitOrder(
        {id, Side::BUY, OrderType::MARKET, 0, qty},
        ts
    );
}

ExecutionReport marketSell(Exchange& ex, TraderId id,
                           Quantity qty, Timestamp ts = 1)
{
    return ex.submitOrder(
        {id, Side::SELL, OrderType::MARKET, 0, qty},
        ts
    );
}

void assertExposure(
    const Exchange& ex,
    TraderId id,
    Quantity buy_qty,
    Quantity sell_qty,
    Cash reserved,
    std::size_t count)
{
    auto exposure = ex.getExposure(id);

    assert(exposure.outstanding_buy_quantity == buy_qty);
    assert(exposure.outstanding_sell_quantity == sell_qty);
    assert(exposure.reserved_cash == reserved);
    assert(exposure.active_order_count == count);
}

void assertOrder(
    const Exchange& ex,
    OrderId id,
    OrderStatus status,
    Quantity remaining)
{
    const auto* record = ex.getOrder(id);

    assert(record != nullptr);
    assert(record->order.status == status);
    assert(record->order.remaining_quantity == remaining);

    const auto* resting = ex.getOrderBook().getOrder(id);

    if(status == OrderStatus::RESTING ||
       status == OrderStatus::PARTIALLY_FILLED)
    {
        assert(resting != nullptr);
        assert(resting->remaining_quantity == remaining);
        assert(resting->status == status);
    }
    else
    {
        assert(resting == nullptr);
    }
}

// ========================================================
// Test 1: Constructor
// ========================================================

void testConstructor()
{
    Exchange ex(makeLimits(), 100);

    assert(ex.traderCount() == 0);
    assert(ex.getOrderBook().empty());
    assert(!ex.getLastTradePrice());
    assert(ex.getReferencePrice() == 100);

    bool threw = false;

    try
    {
        Exchange invalid(makeLimits(), 0);
    }
    catch(const std::invalid_argument&)
    {
        threw = true;
    }

    assert(threw);
}

// ========================================================
// Test 2: Trader registration
// ========================================================

void testTraderRegistration()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 10, 10000);

    assert(ex.hasTrader(10));
    assert(ex.traderCount() == 1);
    assert(ex.getPortfolio(10)->getCash() == 10000);

    bool duplicate = ex.registerTrader(10, 50000);
    bool negative = ex.registerTrader(20, -100);

    assert(!duplicate);
    assert(!negative);
    assert(ex.getPortfolio(10)->getCash() == 10000);
    assert(ex.getPortfolio(20) == nullptr);
}

// ========================================================
// Test 3: Unknown trader
// ========================================================

void testUnknownTrader()
{
    Exchange ex(makeLimits(), 100);

    auto r = buy(ex, 99, 100, 10);

    assert(!r.accepted);
    assert(r.order_id == 0);
    assert(r.status == OrderStatus::REJECTED);
    assert(r.reject_reason ==
           ExchangeRejectReason::UNKNOWN_TRADER);

    assert(ex.getOrderBook().empty());

    registerTrader(ex, 1);

    auto valid = buy(ex, 1, 100, 10);

    assert(valid.order_id == 1);
}

// ========================================================
// Test 4: Resting buy order
// ========================================================

void testRestingBuy()
{
    Exchange ex(makeLimits(), 100);
    registerTrader(ex, 1);

    auto r = buy(ex, 1, 99, 20);

    assert(r.accepted);
    assert(r.status == OrderStatus::RESTING);
    assert(r.filled_quantity == 0);
    assert(r.remaining_quantity == 20);
    assert(r.trades.empty());

    assertOrder(ex, r.order_id, OrderStatus::RESTING, 20);
    assertExposure(ex, 1, 20, 0, 1980, 1);

    assert(ex.getPortfolio(1)->getCash() == 100000);
    assert(ex.getPortfolio(1)->getPosition() == 0);
    assert(ex.getOrderBook().bestBid().value() == 99);
}

// ========================================================
// Test 5: Resting sell order
// ========================================================

void testRestingSell()
{
    Exchange ex(makeLimits(), 100);
    registerTrader(ex, 1);

    auto r = sell(ex, 1, 105, 30);

    assert(r.accepted);

    assertOrder(ex, r.order_id, OrderStatus::RESTING, 30);
    assertExposure(ex, 1, 0, 30, 0, 1);

    assert(ex.getPortfolio(1)->getPosition() == 0);
    assert(ex.getOrderBook().bestAsk().value() == 105);
}

// ========================================================
// Test 6: Complete execution
// ========================================================

void testCompleteExecution()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 10);
    registerTrader(ex, 20);

    auto s = sell(ex, 20, 100, 10);
    auto b = buy(ex, 10, 105, 10);

    assert(b.accepted);
    assert(b.status == OrderStatus::FILLED);
    assert(b.trades.size() == 1);

    const auto& t = b.trades.front();

    assert(t.price == 100);
    assert(t.quantity == 10);
    assert(t.buyer_id == 10);
    assert(t.seller_id == 20);

    assertOrder(ex, s.order_id, OrderStatus::FILLED, 0);
    assertOrder(ex, b.order_id, OrderStatus::FILLED, 0);

    assert(ex.getPortfolio(10)->getCash() == 99000);
    assert(ex.getPortfolio(20)->getCash() == 101000);

    assert(ex.getPortfolio(10)->getPosition() == 10);
    assert(ex.getPortfolio(20)->getPosition() == -10);

    assertExposure(ex, 10, 0, 0, 0, 0);
    assertExposure(ex, 20, 0, 0, 0, 0);

    assert(ex.getOrderBook().empty());
    assert(ex.getLastTradePrice().value() == 100);
}

// ========================================================
// Test 7: Partial incoming execution
// ========================================================

void testPartialIncoming()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    sell(ex, 2, 100, 30);

    auto b = buy(ex, 1, 105, 50);

    assert(b.accepted);
    assert(b.status == OrderStatus::PARTIALLY_FILLED);
    assert(b.filled_quantity == 30);
    assert(b.remaining_quantity == 20);

    assertOrder(
        ex, b.order_id,
        OrderStatus::PARTIALLY_FILLED, 20
    );

    assertExposure(ex, 1, 20, 0, 2100, 1);
    assertExposure(ex, 2, 0, 0, 0, 0);

    assert(ex.getPortfolio(1)->getCash() == 97000);
    assert(ex.getPortfolio(1)->getPosition() == 30);

    assert(ex.getOrderBook().bestBid().value() == 105);
}

// ========================================================
// Test 8: Partial resting execution
// ========================================================

void testPartialResting()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    auto s = sell(ex, 2, 100, 50);
    auto b = buy(ex, 1, 100, 20);

    assert(b.status == OrderStatus::FILLED);

    assertOrder(
        ex, s.order_id,
        OrderStatus::PARTIALLY_FILLED, 30
    );

    assertExposure(ex, 2, 0, 30, 0, 1);
    assert(ex.getPortfolio(2)->getPosition() == -20);
}

// ========================================================
// Test 9: Insufficient cash
// ========================================================

void testInsufficientCash()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1, 1000);

    auto r = buy(ex, 1, 100, 11);

    assert(!r.accepted);
    assert(r.reject_reason ==
           ExchangeRejectReason::RISK_REJECTED);

    assert(r.risk_reject_reason ==
           RiskRejectReason::INSUFFICIENT_CASH);

    assertOrder(ex, r.order_id, OrderStatus::REJECTED, 11);
    assertExposure(ex, 1, 0, 0, 0, 0);

    assert(ex.getPortfolio(1)->getCash() == 1000);
    assert(ex.getOrderBook().empty());
}

// ========================================================
// Test 10: Outstanding cash reservation
// ========================================================

void testOutstandingReservation()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 10, 10000);

    auto first = buy(ex, 10, 100, 80);
    auto second = buy(ex, 10, 100, 50);

    assert(first.accepted);
    assert(!second.accepted);

    assert(second.risk_reject_reason ==
           RiskRejectReason::INSUFFICIENT_CASH);

    assertExposure(ex, 10, 80, 0, 8000, 1);

    assert(ex.getPortfolio(10)->getCash() == 10000);
    assert(ex.getOrderBook().orderCount() == 1);
}

// ========================================================
// Test 11: Outstanding position limit
// ========================================================

void testPositionLimit()
{
    auto limits = makeLimits();
    limits.max_long_position = 100;

    Exchange ex(limits, 100);

    registerTrader(ex, 1);

    auto first = buy(ex, 1, 100, 80);
    auto second = buy(ex, 1, 99, 30);

    assert(first.accepted);
    assert(!second.accepted);

    assert(second.risk_reject_reason ==
           RiskRejectReason::LONG_POSITION_LIMIT);

    assertExposure(ex, 1, 80, 0, 8000, 1);
}

// ========================================================
// Test 12: Cancellation
// ========================================================

void testCancellation()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1, 10000);

    auto b = buy(ex, 1, 100, 80);

    auto c = ex.cancelOrder(1, b.order_id);

    assert(c.success);
    assert(c.cancelled_quantity == 80);

    assertOrder(ex, b.order_id, OrderStatus::CANCELLED, 80);
    assertExposure(ex, 1, 0, 0, 0, 0);

    assert(ex.getPortfolio(1)->getCash() == 10000);
    assert(ex.getOrderBook().empty());

    auto next = buy(ex, 1, 100, 100);
    assert(next.accepted);
}

// ========================================================
// Test 13: Cancellation authorization
// ========================================================

void testCancellationAuthorization()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    auto b = buy(ex, 1, 100, 10);

    auto wrong_owner = ex.cancelOrder(2, b.order_id);
    auto unknown = ex.cancelOrder(99, b.order_id);
    auto missing = ex.cancelOrder(1, 9999);

    assert(!wrong_owner.success);
    assert(wrong_owner.reject_reason ==
           ExchangeRejectReason::NOT_ORDER_OWNER);

    assert(!unknown.success);
    assert(unknown.reject_reason ==
           ExchangeRejectReason::UNKNOWN_TRADER);

    assert(!missing.success);
    assert(missing.reject_reason ==
           ExchangeRejectReason::ORDER_NOT_FOUND);

    assertExposure(ex, 1, 10, 0, 1000, 1);

    auto valid = ex.cancelOrder(1, b.order_id);
    assert(valid.success);

    auto repeated = ex.cancelOrder(1, b.order_id);

    assert(!repeated.success);
    assert(repeated.reject_reason ==
           ExchangeRejectReason::ORDER_NOT_ACTIVE);
}

// ========================================================
// Test 14: Partial fill followed by cancellation
// ========================================================

void testPartialCancellation()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    auto b = buy(ex, 1, 100, 50);
    sell(ex, 2, 100, 20);

    assertExposure(ex, 1, 30, 0, 3000, 1);

    auto c = ex.cancelOrder(1, b.order_id);

    assert(c.success);
    assert(c.cancelled_quantity == 30);

    assertOrder(ex, b.order_id, OrderStatus::CANCELLED, 30);
    assertExposure(ex, 1, 0, 0, 0, 0);

    assert(ex.getPortfolio(1)->getPosition() == 20);
    assert(ex.getPortfolio(1)->getCash() == 98000);
    assert(ex.getOrder(b.order_id)->order.filledQuantity() == 20);
}

// ========================================================
// Test 15: Market buy across multiple levels
// ========================================================

void testMarketSweep()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);
    registerTrader(ex, 3);
    registerTrader(ex, 4);

    sell(ex, 2, 100, 10);
    sell(ex, 3, 102, 20);
    sell(ex, 4, 105, 30);

    auto b = marketBuy(ex, 1, 45);

    assert(b.accepted);
    assert(b.status == OrderStatus::FILLED);
    assert(b.trades.size() == 3);

    assert(b.trades[0].price == 100);
    assert(b.trades[1].price == 102);
    assert(b.trades[2].price == 105);

    assert(b.trades[0].quantity == 10);
    assert(b.trades[1].quantity == 20);
    assert(b.trades[2].quantity == 15);

    Cash cost = 10*100 + 20*102 + 15*105;

    assert(ex.getPortfolio(1)->getCash() == 100000-cost);
    assert(ex.getPortfolio(1)->getPosition() == 45);

    assertExposure(ex, 1, 0, 0, 0, 0);
    assertExposure(ex, 4, 0, 15, 0, 1);

    assert(ex.getLastTradePrice().value() == 105);
}

// ========================================================
// Test 16: Market order reservation bound
// ========================================================

void testMarketReservation()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1, 4650);
    registerTrader(ex, 2);

    sell(ex, 2, 100, 10);
    sell(ex, 2, 102, 20);
    sell(ex, 2, 105, 30);

    auto b = marketBuy(ex, 1, 45);

    // Actual cost: 4615
    // Conservative reservation: 45 * 105 = 4725

    assert(!b.accepted);

    assert(b.risk_reject_reason ==
           RiskRejectReason::INSUFFICIENT_CASH);

    assert(ex.getPortfolio(1)->getCash() == 4650);
    assert(ex.getOrderBook().orderCount() == 3);
}

// ========================================================
// Test 17: Partially filled market order
// ========================================================

void testPartialMarketOrder()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    sell(ex, 2, 100, 10);

    auto b = marketBuy(ex, 1, 30);

    assert(b.accepted);
    assert(b.status == OrderStatus::CANCELLED);
    assert(b.filled_quantity == 10);
    assert(b.remaining_quantity == 20);

    assertOrder(ex, b.order_id, OrderStatus::CANCELLED, 20);
    assertExposure(ex, 1, 0, 0, 0, 0);

    assert(ex.getPortfolio(1)->getCash() == 99000);
    assert(ex.getPortfolio(1)->getPosition() == 10);
    assert(ex.getOrderBook().empty());
}

// ========================================================
// Test 18: Empty market
// ========================================================

void testEmptyMarket()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);

    auto b = marketBuy(ex, 1, 10);

    assert(b.accepted);
    assert(b.status == OrderStatus::CANCELLED);
    assert(b.filled_quantity == 0);
    assert(b.remaining_quantity == 10);

    assertExposure(ex, 1, 0, 0, 0, 0);

    assert(!ex.getLastTradePrice());
    assert(ex.getReferencePrice() == 100);
    assert(ex.getOrderBook().empty());
}

// ========================================================
// Test 19: Market sell
// ========================================================

void testMarketSell()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);
    registerTrader(ex, 2);

    buy(ex, 2, 101, 10);
    buy(ex, 2, 99, 20);

    auto s = marketSell(ex, 1, 25);

    assert(s.accepted);
    assert(s.status == OrderStatus::FILLED);
    assert(s.trades.size() == 2);

    assert(s.trades[0].price == 101);
    assert(s.trades[1].price == 99);

    Cash proceeds = 10*101 + 15*99;

    assert(ex.getPortfolio(1)->getCash() ==
           100000 + proceeds);

    assert(ex.getPortfolio(1)->getPosition() == -25);

    assertExposure(ex, 2, 5, 0, 495, 1);
}

// ========================================================
// Test 20: Self-trade
// ========================================================

void testSelfTrade()
{
    Exchange ex(makeLimits(), 100);

    registerTrader(ex, 1);

    auto s = sell(ex, 1, 100, 10);
    auto b = buy(ex, 1, 100, 10);

    assert(b.accepted);
    assert(b.trades.size() == 1);

    assertOrder(ex, s.order_id, OrderStatus::FILLED, 0);
    assertOrder(ex, b.order_id, OrderStatus::FILLED, 0);

    assert(ex.getPortfolio(1)->getCash() == 100000);
    assert(ex.getPortfolio(1)->getPosition() == 0);

    assertExposure(ex, 1, 0, 0, 0, 0);
    assert(ex.getOrderBook().empty());
}

// ========================================================
// Test 21: Price-time priority
// ========================================================

void testPriceTimePriority()
{
    Exchange ex(makeLimits(), 100);

    for(TraderId id = 1; id <= 4; ++id)
        registerTrader(ex, id);

    auto a = sell(ex, 2, 102, 10, 1);
    auto b = sell(ex, 3, 100, 10, 2);
    auto c = sell(ex, 4, 100, 10, 3);

    auto r = marketBuy(ex, 1, 25, 4);

    assert(r.trades.size() == 3);

    assert(r.trades[0].sell_order_id == b.order_id);
    assert(r.trades[1].sell_order_id == c.order_id);
    assert(r.trades[2].sell_order_id == a.order_id);

    assertOrder(
        ex, a.order_id,
        OrderStatus::PARTIALLY_FILLED, 5
    );
}

// ========================================================
// Test 22: Conservation laws
// ========================================================

void testConservation()
{
    Exchange ex(makeLimits(), 100);

    for(TraderId id = 1; id <= 4; ++id)
        registerTrader(ex, id);

    for(int i = 0; i < 1000; ++i)
    {
        sell(ex, 1, 100, 5);
        buy(ex, 2, 100, 5);

        sell(ex, 2, 101, 5);
        buy(ex, 3, 101, 5);

        sell(ex, 3, 102, 5);
        buy(ex, 4, 102, 5);

        sell(ex, 4, 100, 5);
        buy(ex, 1, 100, 5);

        Cash total_cash = 0;
        Position total_position = 0;
        double total_pnl = 0;

        for(TraderId id = 1; id <= 4; ++id)
        {
            const auto* p = ex.getPortfolio(id);

            total_cash += p->getCash();
            total_position += p->getPosition();
            total_pnl += p->getTotalPnL(
                ex.getReferencePrice()
            );

            assertExposure(ex, id, 0, 0, 0, 0);
        }

        assert(total_cash == 400000);
        assert(total_position == 0);
        assert(std::abs(total_pnl) < 1e-6);
        assert(ex.getOrderBook().empty());
    }
}

// ========================================================
// Main
// ========================================================

int main()
{
    testConstructor();
    testTraderRegistration();
    testUnknownTrader();
    testRestingBuy();
    testRestingSell();
    testCompleteExecution();
    testPartialIncoming();
    testPartialResting();
    testInsufficientCash();
    testOutstandingReservation();
    testPositionLimit();
    testCancellation();
    testCancellationAuthorization();
    testPartialCancellation();
    testMarketSweep();
    testMarketReservation();
    testPartialMarketOrder();
    testEmptyMarket();
    testMarketSell();
    testSelfTrade();
    testPriceTimePriority();
    testConservation();

    std::cout << "All 22 exchange integration tests passed!\n";

    return 0;
}