#include "order_manager.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

using namespace trading;

// ============================================================
// Helper functions
// ============================================================

Order makeOrder(
    OrderId id,
    TraderId trader_id,
    Side side,
    Price price,
    Quantity quantity,
    OrderType type = OrderType::LIMIT)
{
    Order order{};

    order.id = id;
    order.trader_id = trader_id;
    order.side = side;
    order.price = price;
    order.quantity = quantity;
    order.remaining_quantity = quantity;
    order.type = type;
    order.status = OrderStatus::NEW;
    order.timestamp = id;
    order.sequence = id;

    return order;
}

Trade makeTrade(
    OrderId buy_order_id,
    OrderId sell_order_id,
    TraderId buyer_id,
    TraderId seller_id,
    Price price,
    Quantity quantity)
{
    static TradeId next_id = 1;

    Trade trade{};

    trade.id = next_id++;
    trade.buy_order_id = buy_order_id;
    trade.sell_order_id = sell_order_id;
    trade.buyer_id = buyer_id;
    trade.seller_id = seller_id;
    trade.price = price;
    trade.quantity = quantity;
    trade.timestamp = trade.id;
    trade.sequence = trade.id;

    return trade;
}

void registerChecked(OrderManager& oms, const Order& order)
{
    bool success = oms.registerOrder(order);
    assert(success);
}

void acceptChecked(
    OrderManager& oms,
    OrderId id,
    Price reservation_price)
{
    bool success = oms.acceptOrder(id, reservation_price);
    assert(success);
}

void cancelChecked(OrderManager& oms, OrderId id)
{
    bool success = oms.cancelOrder(id);
    assert(success);
}

void rejectChecked(OrderManager& oms, OrderId id)
{
    bool success = oms.rejectOrder(id);
    assert(success);
}

void tradeChecked(OrderManager& oms, const Trade& trade)
{
    bool success = oms.applyTrade(trade);
    assert(success);
}

void restChecked(OrderManager& oms, OrderId id)
{
    bool success = oms.markResting(id);
    assert(success);
}

void submitAccepted(
    OrderManager& oms,
    const Order& order,
    Price reservation_price)
{
    registerChecked(oms, order);
    acceptChecked(oms, order.id, reservation_price);
}

void checkExposure(
    const OrderManager& oms,
    TraderId trader_id,
    Quantity buys,
    Quantity sells,
    Cash reserved,
    std::size_t active_count)
{
    TraderExposure exposure = oms.getExposure(trader_id);

    assert(exposure.outstanding_buy_quantity == buys);
    assert(exposure.outstanding_sell_quantity == sells);
    assert(exposure.reserved_cash == reserved);
    assert(exposure.active_order_count == active_count);

    assert(exposure.outstanding_buy_quantity >= 0);
    assert(exposure.outstanding_sell_quantity >= 0);
    assert(exposure.reserved_cash >= 0);

    assert(oms.activeOrderCount(trader_id) == active_count);
}

void checkOrder(
    const OrderManager& oms,
    OrderId id,
    OrderStatus status,
    Quantity original,
    Quantity remaining,
    Cash executed_notional,
    Price reservation_price,
    Cash reserved_cash)
{
    const OrderRecord* record = oms.getOrder(id);

    assert(record != nullptr);
    assert(record->order.status == status);
    assert(record->order.quantity == original);
    assert(record->order.remaining_quantity == remaining);
    assert(record->order.filledQuantity() == original - remaining);
    assert(record->executed_notional == executed_notional);
    assert(record->reservation_price == reservation_price);
    assert(record->getReservedCash() == reserved_cash);

    bool active =
        status == OrderStatus::ACCEPTED ||
        status == OrderStatus::RESTING ||
        status == OrderStatus::PARTIALLY_FILLED;

    bool terminal =
        status == OrderStatus::FILLED ||
        status == OrderStatus::CANCELLED ||
        status == OrderStatus::REJECTED;

    assert(record->isActive() == active);
    assert(record->isTerminal() == terminal);
    assert(oms.isActive(id) == active);

    double expected_average = 0.0;

    if (original != remaining)
    {
        expected_average =
            static_cast<double>(executed_notional) /
            (original - remaining);
    }

    assert(
        std::abs(
            record->getAverageExecutionPrice() -
            expected_average
        ) < 1e-8
    );
}


// ============================================================
// Test 1: Empty OMS
// ============================================================

void testEmptyOMS()
{
    OrderManager oms;

    assert(oms.orderCount() == 0);
    assert(!oms.contains(100));
    assert(oms.getOrder(100) == nullptr);
    assert(!oms.isActive(100));
    assert(!oms.ownsOrder(1, 100));

    checkExposure(oms, 1, 0, 0, 0, 0);

    assert(!oms.acceptOrder(100, 105));
    assert(!oms.rejectOrder(100));
    assert(!oms.cancelOrder(100));
    assert(!oms.markResting(100));

    std::cout << "Test 1 passed: Empty OMS\n";
}


// ============================================================
// Test 2: Registration
// ============================================================

void testRegistration()
{
    OrderManager oms;

    Order order = makeOrder(101, 1, Side::BUY, 105, 100);

    registerChecked(oms, order);

    assert(oms.contains(101));
    assert(oms.orderCount() == 1);
    assert(oms.ownsOrder(1, 101));
    assert(!oms.ownsOrder(2, 101));

    checkOrder(
        oms, 101, OrderStatus::NEW,
        100, 100, 0, 0, 0
    );

    checkExposure(oms, 1, 0, 0, 0, 0);

    std::cout << "Test 2 passed: Registration\n";
}


// ============================================================
// Test 3: Duplicate IDs
// ============================================================

void testDuplicateIDs()
{
    OrderManager oms;

    Order order = makeOrder(101, 1, Side::BUY, 100, 20);

    registerChecked(oms, order);

    assert(!oms.registerOrder(order));

    rejectChecked(oms, 101);

    // Historical order IDs cannot be reused.
    assert(!oms.registerOrder(order));

    Order other = makeOrder(101, 2, Side::SELL, 200, 50);

    assert(!oms.registerOrder(other));
    assert(oms.orderCount() == 1);

    checkOrder(
        oms, 101, OrderStatus::REJECTED,
        20, 20, 0, 0, 0
    );

    std::cout << "Test 3 passed: Duplicate IDs\n";
}


// ============================================================
// Test 4: Buy acceptance
// ============================================================

void testBuyAcceptance()
{
    OrderManager oms;

    submitAccepted(
        oms,
        makeOrder(101, 1, Side::BUY, 105, 100),
        105
    );

    checkExposure(oms, 1, 100, 0, 10500, 1);

    checkOrder(
        oms, 101, OrderStatus::ACCEPTED,
        100, 100, 0, 105, 10500
    );

    assert(!oms.acceptOrder(101, 105));

    checkExposure(oms, 1, 100, 0, 10500, 1);

    std::cout << "Test 4 passed: Buy acceptance\n";
}


// ============================================================
// Test 5: Sell acceptance
// ============================================================

void testSellAcceptance()
{
    OrderManager oms;

    submitAccepted(
        oms,
        makeOrder(101, 1, Side::SELL, 105, 100),
        105
    );

    checkExposure(oms, 1, 0, 100, 0, 1);

    // Sell reservation price must remain zero.
    checkOrder(
        oms, 101, OrderStatus::ACCEPTED,
        100, 100, 0, 0, 0
    );

    std::cout << "Test 5 passed: Sell acceptance\n";
}


// ============================================================
// Test 6: Multiple orders and traders
// ============================================================

void testMultipleOrders()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 100, 20), 100
    );

    submitAccepted(
        oms, makeOrder(102, 1, Side::BUY, 105, 30), 105
    );

    submitAccepted(
        oms, makeOrder(103, 1, Side::SELL, 110, 40), 0
    );

    submitAccepted(
        oms, makeOrder(104, 2, Side::BUY, 90, 10), 90
    );

    checkExposure(oms, 1, 50, 40, 5150, 3);
    checkExposure(oms, 2, 10, 0, 900, 1);
    checkExposure(oms, 3, 0, 0, 0, 0);

    assert(oms.orderCount() == 4);

    std::cout << "Test 6 passed: Multiple orders and traders\n";
}


// ============================================================
// Test 7: Rejection
// ============================================================

void testRejection()
{
    OrderManager oms;

    registerChecked(
        oms, makeOrder(101, 1, Side::BUY, 100, 20)
    );

    rejectChecked(oms, 101);

    checkOrder(
        oms, 101, OrderStatus::REJECTED,
        20, 20, 0, 0, 0
    );

    checkExposure(oms, 1, 0, 0, 0, 0);

    assert(!oms.rejectOrder(101));
    assert(!oms.acceptOrder(101, 100));
    assert(!oms.cancelOrder(101));
    assert(!oms.markResting(101));

    std::cout << "Test 7 passed: Rejection\n";
}


// ============================================================
// Test 8: Resting transitions
// ============================================================

void testResting()
{
    OrderManager oms;

    registerChecked(
        oms, makeOrder(101, 1, Side::BUY, 100, 20)
    );

    assert(!oms.markResting(101));

    acceptChecked(oms, 101, 100);
    restChecked(oms, 101);

    checkOrder(
        oms, 101, OrderStatus::RESTING,
        20, 20, 0, 100, 2000
    );

    checkExposure(oms, 1, 20, 0, 2000, 1);

    assert(!oms.markResting(101));
    assert(!oms.rejectOrder(101));

    std::cout << "Test 8 passed: Resting transitions\n";
}


// ============================================================
// Test 9: Cancellation without execution
// ============================================================

void testCancellation()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 100, 20), 100
    );

    submitAccepted(
        oms, makeOrder(102, 1, Side::SELL, 110, 30), 0
    );

    restChecked(oms, 101);
    cancelChecked(oms, 101);

    checkExposure(oms, 1, 0, 30, 0, 1);

    checkOrder(
        oms, 101, OrderStatus::CANCELLED,
        20, 20, 0, 100, 0
    );

    cancelChecked(oms, 102);

    checkExposure(oms, 1, 0, 0, 0, 0);

    assert(!oms.cancelOrder(101));
    assert(!oms.acceptOrder(101, 100));
    assert(!oms.markResting(101));
    assert(oms.orderCount() == 2);

    std::cout << "Test 9 passed: Cancellation\n";
}


// ============================================================
// Test 10: Complete fill
// ============================================================

void testCompleteFill()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 20), 105
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 20), 0
    );

    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 100, 20)
    );

    checkOrder(
        oms, 101, OrderStatus::FILLED,
        20, 0, 2000, 105, 0
    );

    checkOrder(
        oms, 102, OrderStatus::FILLED,
        20, 0, 2000, 0, 0
    );

    checkExposure(oms, 1, 0, 0, 0, 0);
    checkExposure(oms, 2, 0, 0, 0, 0);

    assert(oms.orderCount() == 2);
    assert(!oms.cancelOrder(101));
    assert(!oms.acceptOrder(101, 105));

    std::cout << "Test 10 passed: Complete fill\n";
}


// ============================================================
// Test 11: Partial fill
// ============================================================

void testPartialFill()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 100), 105
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 30), 0
    );

    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 100, 30)
    );

    checkOrder(
        oms, 101, OrderStatus::PARTIALLY_FILLED,
        100, 70, 3000, 105, 7350
    );

    checkOrder(
        oms, 102, OrderStatus::FILLED,
        30, 0, 3000, 0, 0
    );

    checkExposure(oms, 1, 70, 0, 7350, 1);
    checkExposure(oms, 2, 0, 0, 0, 0);

    restChecked(oms, 101);

    checkOrder(
        oms, 101, OrderStatus::PARTIALLY_FILLED,
        100, 70, 3000, 105, 7350
    );

    std::cout << "Test 11 passed: Partial fill\n";
}


// ============================================================
// Test 12: Multiple fills and average execution price
// ============================================================

void testMultipleFills()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 30), 105
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 10), 0
    );

    submitAccepted(
        oms, makeOrder(103, 3, Side::SELL, 102, 15), 0
    );

    submitAccepted(
        oms, makeOrder(104, 4, Side::SELL, 105, 5), 0
    );

    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 100, 10)
    );

    checkExposure(oms, 1, 20, 0, 2100, 1);

    tradeChecked(
        oms, makeTrade(101, 103, 1, 3, 102, 15)
    );

    checkExposure(oms, 1, 5, 0, 525, 1);

    tradeChecked(
        oms, makeTrade(101, 104, 1, 4, 105, 5)
    );

    checkOrder(
        oms, 101, OrderStatus::FILLED,
        30, 0, 3055, 105, 0
    );

    checkExposure(oms, 1, 0, 0, 0, 0);

    const auto* record = oms.getOrder(101);

    assert(
        std::abs(
            record->getAverageExecutionPrice() -
            3055.0 / 30.0
        ) < 1e-8
    );

    std::cout << "Test 12 passed: Multiple fills\n";
}


// ============================================================
// Test 13: Cancellation after partial fill
// ============================================================

void testPartialCancellation()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 100), 105
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 40), 0
    );

    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 100, 40)
    );

    cancelChecked(oms, 101);

    checkOrder(
        oms, 101, OrderStatus::CANCELLED,
        100, 60, 4000, 105, 0
    );

    checkExposure(oms, 1, 0, 0, 0, 0);

    assert(oms.getOrder(101)->order.filledQuantity() == 40);

    std::cout << "Test 13 passed: Partial cancellation\n";
}


// ============================================================
// Test 14: Self-trading
// ============================================================

void testSelfTrade()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 100), 105
    );

    submitAccepted(
        oms, makeOrder(102, 1, Side::SELL, 100, 40), 0
    );

    checkExposure(oms, 1, 100, 40, 10500, 2);

    tradeChecked(
        oms, makeTrade(101, 102, 1, 1, 105, 40)
    );

    checkExposure(oms, 1, 60, 0, 6300, 1);

    checkOrder(
        oms, 101, OrderStatus::PARTIALLY_FILLED,
        100, 60, 4200, 105, 6300
    );

    checkOrder(
        oms, 102, OrderStatus::FILLED,
        40, 0, 4200, 0, 0
    );

    cancelChecked(oms, 101);

    checkExposure(oms, 1, 0, 0, 0, 0);

    std::cout << "Test 14 passed: Self-trading\n";
}


// ============================================================
// Test 15: Invalid order acceptance
// ============================================================

void testInvalidOrders()
{
    OrderManager oms;

    auto checkInvalid = [&](Order order, Price reservation)
    {
        registerChecked(oms, order);

        assert(!oms.acceptOrder(order.id, reservation));

        const auto* record = oms.getOrder(order.id);

        assert(record->order.status == OrderStatus::NEW);
        assert(record->reservation_price == 0);
        assert(record->executed_notional == 0);

        checkExposure(oms, order.trader_id, 0, 0, 0, 0);

        rejectChecked(oms, order.id);
    };

    checkInvalid(
        makeOrder(101, 1, Side::BUY, 100, 0), 100
    );

    checkInvalid(
        makeOrder(102, 1, Side::BUY, 100, -10), 100
    );

    checkInvalid(
        makeOrder(103, 1, Side::BUY, 0, 10), 100
    );

    checkInvalid(
        makeOrder(104, 1, Side::SELL, -10, 10), 0
    );

    checkInvalid(
        makeOrder(105, 1, Side::BUY, 100, 10), 0
    );

    checkInvalid(
        makeOrder(106, 1, Side::BUY, 100, 10), 99
    );

    Order invalid = makeOrder(107, 1, Side::BUY, 100, 10);
    invalid.remaining_quantity = 5;
    checkInvalid(invalid, 100);

    invalid = makeOrder(108, 1, Side::BUY, 100, 10);
    invalid.remaining_quantity = 15;
    checkInvalid(invalid, 100);

    invalid = makeOrder(109, 1, Side::BUY, 100, 10);
    invalid.side = static_cast<Side>(255);
    checkInvalid(invalid, 100);

    invalid = makeOrder(110, 1, Side::BUY, 100, 10);
    invalid.type = static_cast<OrderType>(255);
    checkInvalid(invalid, 100);

    invalid = makeOrder(111, 1, Side::BUY, 100, 10);
    invalid.status = OrderStatus::RESTING;

    assert(!oms.registerOrder(invalid));
    assert(!oms.contains(111));

    std::cout << "Test 15 passed: Invalid orders\n";
}


// ============================================================
// Test 16: Invalid trades and atomicity
// ============================================================

void testInvalidTrades()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 105, 100), 105
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 95, 50), 0
    );

    auto checkUnchanged = [&]()
    {
        checkOrder(
            oms, 101, OrderStatus::ACCEPTED,
            100, 100, 0, 105, 10500
        );

        checkOrder(
            oms, 102, OrderStatus::ACCEPTED,
            50, 50, 0, 0, 0
        );

        checkExposure(oms, 1, 100, 0, 10500, 1);
        checkExposure(oms, 2, 0, 50, 0, 1);
    };

    auto checkInvalid = [&](const Trade& trade)
    {
        bool success = oms.applyTrade(trade);
        assert(!success);

        checkUnchanged();
    };

    // Unknown buy order.
    checkInvalid(makeTrade(999, 102, 1, 2, 100, 10));

    // Unknown sell order.
    checkInvalid(makeTrade(101, 999, 1, 2, 100, 10));

    // Same order on both sides.
    checkInvalid(makeTrade(101, 101, 1, 1, 100, 10));

    // Reversed order sides.
    checkInvalid(makeTrade(102, 101, 2, 1, 100, 10));

    // Incorrect buyer.
    checkInvalid(makeTrade(101, 102, 3, 2, 100, 10));

    // Incorrect seller.
    checkInvalid(makeTrade(101, 102, 1, 3, 100, 10));

    // Invalid quantity.
    checkInvalid(makeTrade(101, 102, 1, 2, 100, 0));
    checkInvalid(makeTrade(101, 102, 1, 2, 100, -10));

    // Invalid price.
    checkInvalid(makeTrade(101, 102, 1, 2, 0, 10));
    checkInvalid(makeTrade(101, 102, 1, 2, -100, 10));

    // Insufficient remaining quantity.
    checkInvalid(makeTrade(101, 102, 1, 2, 100, 51));
    checkInvalid(makeTrade(101, 102, 1, 2, 100, 101));

    // Violating limit prices.
    checkInvalid(makeTrade(101, 102, 1, 2, 106, 10));
    checkInvalid(makeTrade(101, 102, 1, 2, 94, 10));

    // A NEW sell order cannot execute.
    registerChecked(
        oms, makeOrder(103, 3, Side::SELL, 100, 10)
    );

    checkInvalid(makeTrade(101, 103, 1, 3, 100, 10));

    checkOrder(
        oms, 103, OrderStatus::NEW,
        10, 10, 0, 0, 0
    );

    // A cancelled order cannot execute.
    acceptChecked(oms, 103, 0);
    cancelChecked(oms, 103);

    checkInvalid(makeTrade(101, 103, 1, 3, 100, 10));

    checkOrder(
        oms, 103, OrderStatus::CANCELLED,
        10, 10, 0, 0, 0
    );

    // Valid trade should still succeed afterward.
    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 100, 10)
    );

    checkExposure(oms, 1, 90, 0, 9450, 1);
    checkExposure(oms, 2, 0, 40, 0, 1);

    std::cout << "Test 16 passed: Invalid trades and atomicity\n";
}


// ============================================================
// Test 17: Market orders
// ============================================================

void testMarketOrders()
{
    OrderManager oms;

    submitAccepted(
        oms,
        makeOrder(
            101, 1, Side::BUY, 0, 100, OrderType::MARKET
        ),
        110
    );

    checkExposure(oms, 1, 100, 0, 11000, 1);

    assert(!oms.markResting(101));

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 30), 0
    );

    // Execution exceeds the market buy reservation bound.
    Trade invalid = makeTrade(101, 102, 1, 2, 111, 30);

    assert(!oms.applyTrade(invalid));

    checkExposure(oms, 1, 100, 0, 11000, 1);
    checkExposure(oms, 2, 0, 30, 0, 1);

    tradeChecked(
        oms, makeTrade(101, 102, 1, 2, 105, 30)
    );

    checkOrder(
        oms, 101, OrderStatus::PARTIALLY_FILLED,
        100, 70, 3150, 110, 7700
    );

    assert(!oms.markResting(101));

    cancelChecked(oms, 101);

    checkExposure(oms, 1, 0, 0, 0, 0);

    // Market sell order.
    submitAccepted(
        oms,
        makeOrder(
            103, 3, Side::SELL, 0, 50, OrderType::MARKET
        ),
        0
    );

    assert(!oms.markResting(103));

    submitAccepted(
        oms, makeOrder(104, 4, Side::BUY, 100, 50), 100
    );

    tradeChecked(
        oms, makeTrade(104, 103, 4, 3, 100, 50)
    );

    checkOrder(
        oms, 103, OrderStatus::FILLED,
        50, 0, 5000, 0, 0
    );

    checkExposure(oms, 3, 0, 0, 0, 0);
    checkExposure(oms, 4, 0, 0, 0, 0);

    std::cout << "Test 17 passed: Market orders\n";
}


// ============================================================
// Test 18: Pointer stability and exposure snapshots
// ============================================================

void testPointerStability()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(1, 1, Side::BUY, 100, 10), 100
    );

    const OrderRecord* original = oms.getOrder(1);

    TraderExposure snapshot = oms.getExposure(1);

    for (OrderId id = 2; id <= 10001; ++id)
    {
        submitAccepted(
            oms,
            makeOrder(id, 1, Side::BUY, 100, 1),
            100
        );
    }

    assert(oms.getOrder(1) == original);
    assert(original->order.id == 1);
    assert(original->order.quantity == 10);

    // Snapshot must remain unchanged.
    assert(snapshot.outstanding_buy_quantity == 10);
    assert(snapshot.reserved_cash == 1000);
    assert(snapshot.active_order_count == 1);

    checkExposure(oms, 1, 10010, 0, 1001000, 10001);

    cancelChecked(oms, 1);

    // Cancellation does not erase the historical record.
    assert(oms.getOrder(1) == original);
    assert(original->order.status == OrderStatus::CANCELLED);

    checkExposure(oms, 1, 10000, 0, 1000000, 10000);

    std::cout << "Test 18 passed: Pointer stability\n";
}


// ============================================================
// Test 19: Clear
// ============================================================

void testClear()
{
    OrderManager oms;

    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 100, 10), 100
    );

    submitAccepted(
        oms, makeOrder(102, 2, Side::SELL, 100, 10), 0
    );

    cancelChecked(oms, 102);

    oms.clear();

    assert(oms.orderCount() == 0);
    assert(!oms.contains(101));
    assert(!oms.contains(102));
    assert(oms.getOrder(101) == nullptr);
    assert(oms.getActiveOrders(1).empty());
    assert(oms.getActiveOrders(2).empty());

    checkExposure(oms, 1, 0, 0, 0, 0);
    checkExposure(oms, 2, 0, 0, 0, 0);

    // IDs can be reused after a complete reset.
    submitAccepted(
        oms, makeOrder(101, 1, Side::BUY, 100, 10), 100
    );

    checkExposure(oms, 1, 10, 0, 1000, 1);

    const auto active = oms.getActiveOrders(1);
    assert(active.size() == 1 && active.front().order.id == 101);

    std::cout << "Test 19 passed: Clear\n";
}


// ============================================================
// Test 20: Randomized exposure invariant testing
// ============================================================

void testRandomizedInvariants()
{
    OrderManager oms;

    constexpr int NUM_TRADERS = 10;
    constexpr int NUM_OPERATIONS = 100000;

    std::mt19937 rng(42);

    std::uniform_int_distribution<int> trader_dist(
        1, NUM_TRADERS
    );

    std::uniform_int_distribution<int> price_dist(90, 110);
    std::uniform_int_distribution<int> quantity_dist(1, 100);
    std::uniform_int_distribution<int> action_dist(0, 3);
    std::uniform_int_distribution<int> side_dist(0, 1);

    std::vector<OrderId> all_ids;
    std::vector<OrderId> active_ids;

    OrderId next_id = 1;

    auto verifyInvariants = [&]()
    {
        std::vector<TraderExposure> expected(NUM_TRADERS + 1);

        for (OrderId id : all_ids)
        {
            const OrderRecord* record = oms.getOrder(id);

            assert(record != nullptr);

            const Order& order = record->order;

            assert(order.quantity > 0);
            assert(order.remaining_quantity >= 0);
            assert(order.remaining_quantity <= order.quantity);
            assert(record->executed_notional >= 0);

            if (order.status == OrderStatus::FILLED)
                assert(order.remaining_quantity == 0);

            if (record->isActive())
            {
                assert(order.remaining_quantity > 0);

                auto& exposure = expected[order.trader_id];

                exposure.active_order_count++;

                if (order.isBuy())
                {
                    exposure.outstanding_buy_quantity +=
                        order.remaining_quantity;

                    exposure.reserved_cash +=
                        order.remaining_quantity *
                        record->reservation_price;
                }
                else
                {
                    exposure.outstanding_sell_quantity +=
                        order.remaining_quantity;
                }
            }
            else
            {
                assert(record->getReservedCash() == 0);
            }
        }

        for (TraderId trader = 1;
             trader <= NUM_TRADERS;
             ++trader)
        {
            const auto& exposure = expected[trader];

            checkExposure(
                oms,
                trader,
                exposure.outstanding_buy_quantity,
                exposure.outstanding_sell_quantity,
                exposure.reserved_cash,
                exposure.active_order_count
            );

            const auto active = oms.getActiveOrders(trader);
            assert(active.size() == exposure.active_order_count);
            for(const auto& record : active)
            {
                assert(record.isActive());
                assert(record.order.trader_id == trader);
            }
        }

        assert(oms.orderCount() == all_ids.size());
    };

    auto removeActive = [&](std::size_t index)
    {
        active_ids[index] = active_ids.back();
        active_ids.pop_back();
    };

    for (int step = 0; step < NUM_OPERATIONS; ++step)
    {
        int action = action_dist(rng);

        // ----------------------------------------------------
        // Register and accept a new order.
        // ----------------------------------------------------

        if (action == 0 || active_ids.empty())
        {
            TraderId trader = trader_dist(rng);

            Side side =
                side_dist(rng) == 0 ? Side::BUY : Side::SELL;

            Price price = price_dist(rng);
            Quantity quantity = quantity_dist(rng);

            Order order = makeOrder(
                next_id++, trader, side, price, quantity
            );

            submitAccepted(
                oms, order, side == Side::BUY ? price : 0
            );

            restChecked(oms, order.id);

            all_ids.push_back(order.id);
            active_ids.push_back(order.id);
        }

        // ----------------------------------------------------
        // Cancel an active order.
        // ----------------------------------------------------

        else if (action == 1)
        {
            std::uniform_int_distribution<std::size_t> dist(
                0, active_ids.size() - 1
            );

            std::size_t index = dist(rng);

            cancelChecked(oms, active_ids[index]);

            removeActive(index);
        }

        // ----------------------------------------------------
        // Attempt a trade between two active orders.
        // ----------------------------------------------------

        else if (action == 2 && active_ids.size() >= 2)
        {
            std::uniform_int_distribution<std::size_t> dist(
                0, active_ids.size() - 1
            );

            std::size_t i = dist(rng);
            std::size_t j = dist(rng);

            if (i != j)
            {
                const OrderRecord* a =
                    oms.getOrder(active_ids[i]);

                const OrderRecord* b =
                    oms.getOrder(active_ids[j]);

                if (a->order.side != b->order.side)
                {
                    const OrderRecord* buy =
                        a->order.isBuy() ? a : b;

                    const OrderRecord* sell =
                        a->order.isSell() ? a : b;

                    if (buy->order.price >= sell->order.price)
                    {
                        Quantity max_quantity =
                            buy->order.remaining_quantity <
                            sell->order.remaining_quantity
                            ? buy->order.remaining_quantity
                            : sell->order.remaining_quantity;

                        std::uniform_int_distribution<Quantity>
                            fill_dist(1, max_quantity);

                        Quantity quantity = fill_dist(rng);

                        Trade trade = makeTrade(
                            buy->order.id,
                            sell->order.id,
                            buy->order.trader_id,
                            sell->order.trader_id,
                            sell->order.price,
                            quantity
                        );

                        tradeChecked(oms, trade);

                        // Remove larger index first to preserve
                        // the smaller index during swap-and-pop.

                        std::size_t high = i > j ? i : j;
                        std::size_t low = i > j ? j : i;

                        if (!oms.isActive(active_ids[high]))
                            removeActive(high);

                        if (!oms.isActive(active_ids[low]))
                            removeActive(low);
                    }
                }
            }
        }

        // ----------------------------------------------------
        // Register and reject an order.
        // ----------------------------------------------------

        else if (action == 3)
        {
            Order order = makeOrder(
                next_id++,
                trader_dist(rng),
                Side::BUY,
                price_dist(rng),
                quantity_dist(rng)
            );

            registerChecked(oms, order);
            rejectChecked(oms, order.id);

            all_ids.push_back(order.id);
        }

        // Recompute exposures periodically rather than
        // after every operation to keep the test efficient.

        if (step % 100 == 0)
            verifyInvariants();
    }

    verifyInvariants();

    // Cancel all remaining active orders.

    while (!active_ids.empty())
    {
        cancelChecked(oms, active_ids.back());
        active_ids.pop_back();
    }

    verifyInvariants();

    for (TraderId trader = 1;
         trader <= NUM_TRADERS;
         ++trader)
    {
        checkExposure(oms, trader, 0, 0, 0, 0);
    }

    std::cout
        << "Test 20 passed: "
        << NUM_OPERATIONS
        << " randomized operations\n";
}


// ============================================================
// Main
// ============================================================

int main()
{
    testEmptyOMS();
    testRegistration();
    testDuplicateIDs();
    testBuyAcceptance();
    testSellAcceptance();
    testMultipleOrders();
    testRejection();
    testResting();
    testCancellation();
    testCompleteFill();
    testPartialFill();
    testMultipleFills();
    testPartialCancellation();
    testSelfTrade();
    testInvalidOrders();
    testInvalidTrades();
    testMarketOrders();
    testPointerStability();
    testClear();
    testRandomizedInvariants();

    std::cout << "\n====================================\n";
    std::cout << "ALL 20 ORDER MANAGER TESTS PASSED\n";
    std::cout << "====================================\n";

    return 0;
}
