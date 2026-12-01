#include "matching_engine.hpp"
#include <cassert>
#include <iostream>

using namespace trading;

// Helper function to create a fresh order
Order makeOrder(
    OrderId id,
    Side side,
    Price price,
    Quantity quantity,
    OrderType type = OrderType::LIMIT)
{
    Order o{};

    o.id = id;
    o.trader_id = id + 100;
    o.side = side;
    o.price = price;
    o.quantity = quantity;
    o.remaining_quantity = quantity;
    o.type = type;
    o.status = OrderStatus::NEW;
    o.timestamp = id * 100;
    o.sequence = id;

    return o;
}

// Verify that the order book is uncrossed
void checkUncrossed(const MatchingEngine& engine)
{
    const auto& book = engine.getOrderBook();

    auto bid = book.bestBid();
    auto ask = book.bestAsk();

    if (bid && ask)
        assert(*bid < *ask);
}

// Verify quantity conservation
void checkResult(const MatchResult& result, Quantity original)
{
    Quantity total = 0;

    for (const auto& trade : result.trades)
    {
        assert(trade.quantity > 0);
        assert(trade.price > 0);

        total += trade.quantity;
    }

    assert(total == result.filled_quantity);

    assert(result.filled_quantity +
           result.remaining_quantity == original);
}

// Test 1: Initially empty book
void testEmptyBook()
{
    MatchingEngine engine;

    assert(engine.getOrderBook().empty());
    assert(engine.getOrderBook().orderCount() == 0);
    assert(!engine.getOrderBook().bestBid());
    assert(!engine.getOrderBook().bestAsk());

    std::cout << "[PASS] Empty book\n";
}

// Test 2: Non-crossing limit orders
void testRestingOrders()
{
    MatchingEngine engine;

    auto r1 = engine.processOrder(
        makeOrder(1, Side::BUY, 99, 10));

    auto r2 = engine.processOrder(
        makeOrder(2, Side::SELL, 101, 20));

    assert(r1.status == OrderStatus::RESTING);
    assert(r2.status == OrderStatus::RESTING);

    assert(r1.trades.empty());
    assert(r2.trades.empty());

    checkResult(r1, 10);
    checkResult(r2, 20);

    const auto& book = engine.getOrderBook();

    assert(book.orderCount() == 2);
    assert(book.bestBid() == 99);
    assert(book.bestAsk() == 101);
    assert(book.spread() == 2);

    checkUncrossed(engine);

    std::cout << "[PASS] Resting orders\n";
}

// Test 3: Complete execution of both orders
void testCompleteFill()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    auto r = engine.processOrder(
        makeOrder(2, Side::BUY, 105, 10));

    assert(r.order_id == 2);
    assert(r.status == OrderStatus::FILLED);
    assert(r.filled_quantity == 10);
    assert(r.remaining_quantity == 0);
    assert(r.trades.size() == 1);

    const auto& t = r.trades[0];

    assert(t.price == 100);
    assert(t.quantity == 10);
    assert(t.buy_order_id == 2);
    assert(t.sell_order_id == 1);
    assert(t.buyer_id == 102);
    assert(t.seller_id == 101);
    assert(t.aggressor_side == Side::BUY);
    assert(t.timestamp == 200);
    assert(t.id == 1);
    assert(t.sequence == 1);

    assert(engine.getOrderBook().empty());

    checkResult(r, 10);

    std::cout << "[PASS] Complete fill\n";
}

// Test 4: Partial fill of resting order
void testPartialRestingFill()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 30));

    auto r = engine.processOrder(
        makeOrder(2, Side::BUY, 105, 10));

    assert(r.status == OrderStatus::FILLED);
    assert(r.trades.size() == 1);

    const auto& book = engine.getOrderBook();

    assert(book.orderCount() == 1);
    assert(book.contains(1));
    assert(!book.contains(2));

    const Order* o = book.getOrder(1);

    assert(o != nullptr);
    assert(o->quantity == 30);
    assert(o->remaining_quantity == 20);
    assert(o->filledQuantity() == 10);
    assert(o->status == OrderStatus::PARTIALLY_FILLED);
    assert(book.askVolumeAt(100) == 20);

    checkResult(r, 10);
    checkUncrossed(engine);

    std::cout << "[PASS] Partial resting fill\n";
}

// Test 5: Partial fill of incoming limit order
void testPartialIncomingFill()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    auto r = engine.processOrder(
        makeOrder(2, Side::BUY, 105, 30));

    assert(r.status == OrderStatus::PARTIALLY_FILLED);
    assert(r.filled_quantity == 10);
    assert(r.remaining_quantity == 20);

    const auto& book = engine.getOrderBook();

    assert(book.orderCount() == 1);
    assert(!book.contains(1));
    assert(book.contains(2));
    assert(book.bestBid() == 105);
    assert(!book.bestAsk());

    const Order* o = book.getOrder(2);

    assert(o != nullptr);
    assert(o->quantity == 30);
    assert(o->remaining_quantity == 20);
    assert(o->status == OrderStatus::PARTIALLY_FILLED);

    checkResult(r, 30);
    checkUncrossed(engine);

    std::cout << "[PASS] Partial incoming fill\n";
}

// Test 6: Sell-side execution
void testSellMatching()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::BUY, 105, 20));

    auto r = engine.processOrder(
        makeOrder(2, Side::SELL, 100, 10));

    assert(r.status == OrderStatus::FILLED);
    assert(r.trades.size() == 1);

    const auto& t = r.trades[0];

    assert(t.price == 105);
    assert(t.quantity == 10);
    assert(t.buy_order_id == 1);
    assert(t.sell_order_id == 2);
    assert(t.buyer_id == 101);
    assert(t.seller_id == 102);
    assert(t.aggressor_side == Side::SELL);

    assert(engine.getOrderBook().bidVolumeAt(105) == 10);

    checkResult(r, 10);
    checkUncrossed(engine);

    std::cout << "[PASS] Sell-side matching\n";
}

// Test 7: FIFO priority and preservation after partial fill
void testFIFO()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 100, 20));

    engine.processOrder(
        makeOrder(3, Side::SELL, 100, 30));

    auto r = engine.processOrder(
        makeOrder(4, Side::BUY, 100, 25));

    assert(r.trades.size() == 2);

    assert(r.trades[0].sell_order_id == 1);
    assert(r.trades[0].quantity == 10);

    assert(r.trades[1].sell_order_id == 2);
    assert(r.trades[1].quantity == 15);

    const auto& book = engine.getOrderBook();

    assert(!book.contains(1));
    assert(book.contains(2));
    assert(book.contains(3));
    assert(book.getOrder(2)->remaining_quantity == 5);
    assert(book.getOrder(3)->remaining_quantity == 30);

    // Order 2 must retain priority over order 3.
    auto r2 = engine.processOrder(
        makeOrder(5, Side::BUY, 100, 10));

    assert(r2.trades.size() == 2);

    assert(r2.trades[0].sell_order_id == 2);
    assert(r2.trades[0].quantity == 5);

    assert(r2.trades[1].sell_order_id == 3);
    assert(r2.trades[1].quantity == 5);

    assert(!book.contains(2));
    assert(book.getOrder(3)->remaining_quantity == 25);

    checkResult(r, 25);
    checkResult(r2, 10);
    checkUncrossed(engine);

    std::cout << "[PASS] FIFO priority\n";
}

// Test 8: Price priority over arrival priority
void testPricePriority()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 103, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 101, 10));

    engine.processOrder(
        makeOrder(3, Side::SELL, 102, 10));

    auto r = engine.processOrder(
        makeOrder(4, Side::BUY, 105, 25));

    assert(r.trades.size() == 3);

    assert(r.trades[0].sell_order_id == 2);
    assert(r.trades[0].price == 101);
    assert(r.trades[0].quantity == 10);

    assert(r.trades[1].sell_order_id == 3);
    assert(r.trades[1].price == 102);
    assert(r.trades[1].quantity == 10);

    assert(r.trades[2].sell_order_id == 1);
    assert(r.trades[2].price == 103);
    assert(r.trades[2].quantity == 5);

    assert(engine.getOrderBook().askVolumeAt(103) == 5);

    checkResult(r, 25);
    checkUncrossed(engine);

    std::cout << "[PASS] Price priority\n";
}

// Test 9: Stop matching at the limit price
void testLimitPriceProtection()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 105, 20));

    auto r = engine.processOrder(
        makeOrder(3, Side::BUY, 102, 30));

    assert(r.trades.size() == 1);
    assert(r.trades[0].price == 100);

    assert(r.filled_quantity == 10);
    assert(r.remaining_quantity == 20);
    assert(r.status == OrderStatus::PARTIALLY_FILLED);

    const auto& book = engine.getOrderBook();

    assert(book.bestBid() == 102);
    assert(book.bestAsk() == 105);
    assert(book.bidVolumeAt(102) == 20);
    assert(book.askVolumeAt(105) == 20);

    checkResult(r, 30);
    checkUncrossed(engine);

    std::cout << "[PASS] Limit price protection\n";
}

// Test 10: Completely filled market order
void testMarketCompleteFill()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 101, 20));

    auto r = engine.processOrder(
        makeOrder(3, Side::BUY, 0, 25,
                  OrderType::MARKET));

    assert(r.status == OrderStatus::FILLED);
    assert(r.trades.size() == 2);
    assert(r.filled_quantity == 25);
    assert(r.remaining_quantity == 0);

    assert(r.trades[0].price == 100);
    assert(r.trades[1].price == 101);

    const auto& book = engine.getOrderBook();

    assert(!book.contains(3));
    assert(book.askVolumeAt(101) == 5);

    checkResult(r, 25);

    std::cout << "[PASS] Complete market fill\n";
}

// Test 11: Market order with insufficient liquidity
void testMarketPartialFill()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 101, 20));

    auto r = engine.processOrder(
        makeOrder(3, Side::BUY, 0, 50,
                  OrderType::MARKET));

    assert(r.status == OrderStatus::CANCELLED);
    assert(r.filled_quantity == 30);
    assert(r.remaining_quantity == 20);
    assert(r.trades.size() == 2);

    assert(engine.getOrderBook().empty());

    checkResult(r, 50);

    std::cout << "[PASS] Partial market fill\n";
}

// Test 12: Market order against empty book
void testMarketEmptyBook()
{
    MatchingEngine engine;

    auto r = engine.processOrder(
        makeOrder(1, Side::BUY, 0, 50,
                  OrderType::MARKET));

    assert(r.status == OrderStatus::CANCELLED);
    assert(r.filled_quantity == 0);
    assert(r.remaining_quantity == 50);
    assert(r.trades.empty());

    assert(engine.getOrderBook().empty());

    checkResult(r, 50);

    std::cout << "[PASS] Market order against empty book\n";
}

// Test 13: Market sell order
void testMarketSell()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::BUY, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::BUY, 105, 20));

    auto r = engine.processOrder(
        makeOrder(3, Side::SELL, 0, 40,
                  OrderType::MARKET));

    assert(r.status == OrderStatus::CANCELLED);
    assert(r.filled_quantity == 30);
    assert(r.remaining_quantity == 10);

    assert(r.trades.size() == 2);

    assert(r.trades[0].price == 105);
    assert(r.trades[0].quantity == 20);

    assert(r.trades[1].price == 100);
    assert(r.trades[1].quantity == 10);

    assert(engine.getOrderBook().empty());

    checkResult(r, 40);

    std::cout << "[PASS] Market sell\n";
}

// Test 14: Invalid orders
void testInvalidOrders()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 20));

    auto checkRejected = [&](const Order& o)
    {
        auto r = engine.processOrder(o);

        assert(r.order_id == o.id);
        assert(r.status == OrderStatus::REJECTED);
        assert(r.filled_quantity == 0);
        assert(r.remaining_quantity == o.remaining_quantity);
        assert(r.trades.empty());

        // Invalid orders must not mutate the book.
        assert(engine.getOrderBook().orderCount() == 1);
        assert(engine.getOrderBook().askVolumeAt(100) == 20);
    };

    checkRejected(makeOrder(2, Side::BUY, 105, 0));
    checkRejected(makeOrder(2, Side::BUY, 105, -10));
    checkRejected(makeOrder(2, Side::BUY, 0, 10));
    checkRejected(makeOrder(2, Side::BUY, -100, 10));

    auto o = makeOrder(2, Side::BUY, 105, 10);

    o.remaining_quantity = 5;
    checkRejected(o);

    o.remaining_quantity = 15;
    checkRejected(o);

    o.remaining_quantity = -1;
    checkRejected(o);

    o.remaining_quantity = 10;
    o.status = OrderStatus::RESTING;
    checkRejected(o);

    o.status = OrderStatus::NEW;
    o.side = static_cast<Side>(255);
    checkRejected(o);

    o.side = Side::BUY;
    o.type = static_cast<OrderType>(255);
    checkRejected(o);

    // Rejected orders must not consume trade IDs.
    auto r = engine.processOrder(
        makeOrder(2, Side::BUY, 105, 10));

    assert(r.trades.size() == 1);
    assert(r.trades[0].id == 1);
    assert(r.trades[0].sequence == 1);

    std::cout << "[PASS] Invalid orders\n";
}

// Test 15: Duplicate ID before matching
void testDuplicateID()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 20));

    auto r = engine.processOrder(
        makeOrder(1, Side::BUY, 105, 10));

    assert(r.status == OrderStatus::REJECTED);
    assert(r.trades.empty());
    assert(r.filled_quantity == 0);

    const auto& book = engine.getOrderBook();

    assert(book.orderCount() == 1);
    assert(book.askVolumeAt(100) == 20);
    assert(book.getOrder(1)->side == Side::SELL);

    std::cout << "[PASS] Duplicate order ID\n";
}

// Test 16: Cancellation
void testCancellation()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::BUY, 100, 20));

    engine.processOrder(
        makeOrder(2, Side::BUY, 99, 10));

    bool cancelled = engine.cancelOrder(1);

    assert(cancelled);
    assert(!engine.getOrderBook().contains(1));
    assert(engine.getOrderBook().bestBid() == 99);

    cancelled = engine.cancelOrder(1);
    assert(!cancelled);

    cancelled = engine.cancelOrder(999);
    assert(!cancelled);

    cancelled = engine.cancelOrder(2);
    assert(cancelled);

    assert(engine.getOrderBook().empty());

    std::cout << "[PASS] Cancellation\n";
}

// Test 17: Cancellation after partial execution
void testPartialCancellation()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 30));

    auto r = engine.processOrder(
        makeOrder(2, Side::BUY, 105, 10));

    assert(r.filled_quantity == 10);
    assert(engine.getOrderBook().askVolumeAt(100) == 20);

    bool cancelled = engine.cancelOrder(1);

    assert(cancelled);
    assert(engine.getOrderBook().empty());

    // Previously generated trades remain unchanged.
    assert(r.trades.size() == 1);
    assert(r.trades[0].quantity == 10);

    std::cout << "[PASS] Partial order cancellation\n";
}

// Test 18: Trade IDs and sequence numbers
void testTradeIDs()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    engine.processOrder(
        makeOrder(2, Side::SELL, 101, 10));

    auto r1 = engine.processOrder(
        makeOrder(3, Side::BUY, 105, 15));

    auto r2 = engine.processOrder(
        makeOrder(4, Side::BUY, 105, 5));

    assert(r1.trades.size() == 2);
    assert(r2.trades.size() == 1);

    assert(r1.trades[0].id == 1);
    assert(r1.trades[1].id == 2);
    assert(r2.trades[0].id == 3);

    assert(r1.trades[0].sequence == 1);
    assert(r1.trades[1].sequence == 2);
    assert(r2.trades[0].sequence == 3);

    assert(engine.getOrderBook().empty());

    std::cout << "[PASS] Trade IDs and sequences\n";
}

// Test 19: Caller order must remain unchanged
void testPassByValue()
{
    MatchingEngine engine;

    engine.processOrder(
        makeOrder(1, Side::SELL, 100, 10));

    Order incoming = makeOrder(2, Side::BUY, 105, 10);

    auto r = engine.processOrder(incoming);

    assert(r.status == OrderStatus::FILLED);

    assert(incoming.status == OrderStatus::NEW);
    assert(incoming.quantity == 10);
    assert(incoming.remaining_quantity == 10);

    std::cout << "[PASS] Pass-by-value semantics\n";
}

// Test 20: Large order sweeping many resting orders
void testLargeSweep()
{
    MatchingEngine engine;

    constexpr int N = 10000;

    for (int i = 1; i <= N; ++i)
    {
        auto r = engine.processOrder(
            makeOrder(i, Side::SELL, 100, 1));

        assert(r.status == OrderStatus::RESTING);
    }

    assert(engine.getOrderBook().orderCount() == N);

    auto r = engine.processOrder(
        makeOrder(N + 1, Side::BUY, 100, N));

    assert(r.status == OrderStatus::FILLED);
    assert(r.trades.size() == N);
    assert(r.filled_quantity == N);
    assert(r.remaining_quantity == 0);

    for (int i = 0; i < N; ++i)
    {
        assert(r.trades[i].sell_order_id ==
               static_cast<OrderId>(i + 1));

        assert(r.trades[i].id ==
               static_cast<TradeId>(i + 1));

        assert(r.trades[i].quantity == 1);
        assert(r.trades[i].price == 100);
    }

    assert(engine.getOrderBook().empty());

    checkResult(r, N);

    std::cout << "[PASS] Large sweep of 10000 orders\n";
}

int main()
{
    testEmptyBook();
    testRestingOrders();
    testCompleteFill();
    testPartialRestingFill();
    testPartialIncomingFill();
    testSellMatching();
    testFIFO();
    testPricePriority();
    testLimitPriceProtection();
    testMarketCompleteFill();
    testMarketPartialFill();
    testMarketEmptyBook();
    testMarketSell();
    testInvalidOrders();
    testDuplicateID();
    testCancellation();
    testPartialCancellation();
    testTradeIDs();
    testPassByValue();
    testLargeSweep();

    std::cout << "\n==============================\n";
    std::cout << "ALL 20 MATCHING ENGINE TESTS PASSED\n";
    std::cout << "==============================\n";

    return 0;
}