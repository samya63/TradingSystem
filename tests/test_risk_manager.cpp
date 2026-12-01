#include "risk_manager.hpp"

#include <cassert>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace trading;
using Reason = RiskRejectReason;

constexpr auto MAX_INT = std::numeric_limits<std::int64_t>::max();
constexpr auto MIN_INT = std::numeric_limits<std::int64_t>::min();

// ============================================================
// Helper functions
// ============================================================

Order makeOrder(
    Side side = Side::BUY,
    Quantity quantity = 10,
    Price price = 100,
    OrderType type = OrderType::LIMIT,
    TraderId trader_id = 1)
{
    Order order{};

    order.id = 1;
    order.trader_id = trader_id;
    order.side = side;
    order.quantity = quantity;
    order.remaining_quantity = quantity;
    order.price = price;
    order.type = type;
    order.status = OrderStatus::NEW;

    return order;
}

RiskContext makeContext()
{
    RiskContext context{};

    context.reference_price = 100;
    context.estimated_execution_price = 105;

    return context;
}

RiskLimits makeLimits()
{
    RiskLimits limits{};

    limits.max_order_quantity = 100;
    limits.max_long_position = 100;
    limits.max_short_position = 100;
    limits.max_order_notional = 10000;
    limits.max_price_deviation = 0.1;
    limits.enforce_cash_limit = true;

    return limits;
}

RiskLimits makeWideLimits()
{
    RiskLimits limits{};

    limits.max_order_quantity = MAX_INT;
    limits.max_long_position = MAX_INT;
    limits.max_short_position = MAX_INT;
    limits.max_order_notional = MAX_INT;
    limits.max_price_deviation = 1.0;
    limits.enforce_cash_limit = true;

    return limits;
}

void expectAccepted(const RiskResult& result)
{
    assert(result.accepted);
    assert(result.reason == Reason::NONE);
}

void expectRejected(
    const RiskResult& result,
    Reason expected_reason)
{
    assert(!result.accepted);
    assert(result.reason == expected_reason);
}

void expectInvalidLimits(const RiskLimits& limits)
{
    bool thrown = false;

    try
    {
        RiskManager manager(limits);
    }
    catch (const std::invalid_argument&)
    {
        thrown = true;
    }

    assert(thrown);
}

void createPosition(
    Portfolio& portfolio,
    Side side,
    Quantity quantity,
    Price price)
{
    Trade trade{};

    trade.id = 1;
    trade.price = price;
    trade.quantity = quantity;

    if (side == Side::BUY)
    {
        trade.buyer_id = portfolio.getTraderId();
        trade.seller_id = 999;
    }
    else
    {
        trade.seller_id = portfolio.getTraderId();
        trade.buyer_id = 999;
    }

    bool applied = portfolio.applyTrade(trade);
    assert(applied);
}

// ============================================================
// Test 1: Default configuration
// ============================================================

void testDefaultConfiguration()
{
    RiskManager manager(RiskLimits{});

    const auto& limits = manager.getLimits();

    assert(limits.max_order_quantity == 100);
    assert(limits.max_long_position == 1000);
    assert(limits.max_short_position == 1000);
    assert(limits.max_order_notional == 100000);
    assert(limits.max_price_deviation == 0.1);
    assert(limits.enforce_cash_limit);
}

// ============================================================
// Test 2: Invalid integer limits
// ============================================================

void testInvalidIntegerLimits()
{
    auto limits = makeLimits();

    limits.max_order_quantity = 0;
    expectInvalidLimits(limits);

    limits = makeLimits();
    limits.max_order_quantity = -1;
    expectInvalidLimits(limits);

    limits = makeLimits();
    limits.max_long_position = -1;
    expectInvalidLimits(limits);

    limits = makeLimits();
    limits.max_short_position = -1;
    expectInvalidLimits(limits);

    limits = makeLimits();
    limits.max_order_notional = 0;
    expectInvalidLimits(limits);

    limits = makeLimits();
    limits.max_order_notional = -1;
    expectInvalidLimits(limits);
}

// ============================================================
// Test 3: Invalid floating-point limits
// ============================================================

void testInvalidFloatingPointLimits()
{
    auto limits = makeLimits();

    limits.max_price_deviation = -0.1;
    expectInvalidLimits(limits);

    limits.max_price_deviation =
        std::numeric_limits<double>::infinity();

    expectInvalidLimits(limits);

    limits.max_price_deviation =
        -std::numeric_limits<double>::infinity();

    expectInvalidLimits(limits);

    limits.max_price_deviation =
        std::numeric_limits<double>::quiet_NaN();

    expectInvalidLimits(limits);
}

// ============================================================
// Test 4: Configuration updates and exception safety
// ============================================================

void testSetLimits()
{
    RiskManager manager(makeLimits());

    auto limits = makeLimits();

    limits.max_order_quantity = 200;
    limits.max_long_position = 500;
    limits.max_short_position = 300;
    limits.max_order_notional = 50000;
    limits.max_price_deviation = 0.2;
    limits.enforce_cash_limit = false;

    manager.setLimits(limits);

    assert(manager.getLimits().max_order_quantity == 200);
    assert(manager.getLimits().max_long_position == 500);
    assert(manager.getLimits().max_short_position == 300);
    assert(manager.getLimits().max_order_notional == 50000);
    assert(manager.getLimits().max_price_deviation == 0.2);
    assert(!manager.getLimits().enforce_cash_limit);

    limits.max_order_quantity = -1;
    limits.max_long_position = 999;

    bool thrown = false;

    try
    {
        manager.setLimits(limits);
    }
    catch (const std::invalid_argument&)
    {
        thrown = true;
    }

    assert(thrown);

    // Previous configuration must remain unchanged.

    assert(manager.getLimits().max_order_quantity == 200);
    assert(manager.getLimits().max_long_position == 500);
    assert(manager.getLimits().max_short_position == 300);
    assert(manager.getLimits().max_order_notional == 50000);
    assert(manager.getLimits().max_price_deviation == 0.2);
    assert(!manager.getLimits().enforce_cash_limit);
}

// ============================================================
// Test 5: Valid orders
// ============================================================

void testValidOrders()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY),
            portfolio,
            context));

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL),
            portfolio,
            context));
}

// ============================================================
// Test 6: Structurally invalid orders
// ============================================================

void testInvalidOrders()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    auto checkInvalid = [&](const Order& order)
    {
        expectRejected(
            manager.checkOrder(order, portfolio, context),
            Reason::INVALID_ORDER);
    };

    checkInvalid(makeOrder(Side::BUY, 0));
    checkInvalid(makeOrder(Side::BUY, -10));

    checkInvalid(makeOrder(Side::BUY, 10, 0));
    checkInvalid(makeOrder(Side::BUY, 10, -100));

    auto order = makeOrder();

    order.remaining_quantity = 5;
    checkInvalid(order);

    order.remaining_quantity = 11;
    checkInvalid(order);

    order.remaining_quantity = -1;
    checkInvalid(order);

    order = makeOrder();
    order.status = OrderStatus::ACCEPTED;
    checkInvalid(order);

    order.status = OrderStatus::RESTING;
    checkInvalid(order);

    order.status = OrderStatus::FILLED;
    checkInvalid(order);

    order.status = OrderStatus::CANCELLED;
    checkInvalid(order);

    order = makeOrder();
    order.side = static_cast<Side>(255);
    checkInvalid(order);

    order = makeOrder();
    order.type = static_cast<OrderType>(255);
    checkInvalid(order);
}

// ============================================================
// Test 7: Trader ownership
// ============================================================

void testTraderMismatch()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    auto order = makeOrder();

    order.trader_id = 2;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::TRADER_MISMATCH);
}

// ============================================================
// Test 8: Quantity limit
// ============================================================

void testQuantityLimit()
{
    auto limits = makeLimits();

    limits.max_long_position = 1000;
    limits.max_order_notional = 1000000;

    RiskManager manager(limits);
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 99),
            portfolio, context));

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 100),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 101),
            portfolio, context),
        Reason::ORDER_QUANTITY_LIMIT);
}

// ============================================================
// Test 9: Long position limit
// ============================================================

void testLongPositionLimit()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    createPosition(portfolio, Side::BUY, 60, 100);

    assert(portfolio.getPosition() == 60);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 40),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 41),
            portfolio, context),
        Reason::LONG_POSITION_LIMIT);
}

// ============================================================
// Test 10: Short position limit
// ============================================================

void testShortPositionLimit()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    createPosition(portfolio, Side::SELL, 60, 100);

    assert(portfolio.getPosition() == -60);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 40),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::SELL, 41),
            portfolio, context),
        Reason::SHORT_POSITION_LIMIT);
}

// ============================================================
// Test 11: Outstanding buy exposure
// ============================================================

void testOutstandingBuyExposure()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    createPosition(portfolio, Side::BUY, 20, 100);

    context.exposure.outstanding_buy_quantity = 30;
    context.exposure.outstanding_sell_quantity = 70;
    context.exposure.reserved_cash = 3000;

    // Worst-case long position = 20 + 30 + 50 = 100

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 50),
            portfolio, context));

    // Outstanding sells must not offset outstanding buys.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 51),
            portfolio, context),
        Reason::LONG_POSITION_LIMIT);
}

// ============================================================
// Test 12: Outstanding sell exposure and reducing risk
// ============================================================

void testOutstandingSellExposure()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    createPosition(portfolio, Side::SELL, 30, 100);

    context.exposure.outstanding_buy_quantity = 40;
    context.exposure.outstanding_sell_quantity = 50;
    context.exposure.reserved_cash = 4000;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 20),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::SELL, 21),
            portfolio, context),
        Reason::SHORT_POSITION_LIMIT);

    // Trader already exceeds short limit.
    // A buy reducing the short position should still pass.

    Portfolio short_portfolio(1, 100000);

    createPosition(
        short_portfolio,
        Side::SELL,
        120,
        100);

    context = makeContext();

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 10),
            short_portfolio, context));

    // Likewise, selling can reduce an excessive long position.

    Portfolio long_portfolio(1, 100000);

    createPosition(
        long_portfolio,
        Side::BUY,
        120,
        100);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 10),
            long_portfolio, context));
}

// ============================================================
// Test 13: Notional limit
// ============================================================

void testNotionalLimit()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 99, 100),
            portfolio, context));

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 100, 100),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 100, 101),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::SELL, 100, 101),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    // Non-divisible notional limit.

    auto limits = makeLimits();

    limits.max_order_notional = 1000;

    manager.setLimits(limits);

    context.reference_price = 30;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 33, 30),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 34, 30),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);
}

// ============================================================
// Test 14: Available cash
// ============================================================

void testCashLimit()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 5000);
    auto context = makeContext();

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 49),
            portfolio, context));

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 50),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 51),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);

    Portfolio empty_portfolio(1, 0);

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 1),
            empty_portfolio, context),
        Reason::INSUFFICIENT_CASH);
}

// ============================================================
// Test 15: Reserved cash
// ============================================================

void testReservedCash()
{
    auto limits = makeLimits();

    limits.max_long_position = 1000;

    RiskManager manager(limits);
    Portfolio portfolio(1, 20000);
    auto context = makeContext();

    context.exposure.reserved_cash = 12000;
    context.exposure.outstanding_buy_quantity = 120;

    // Available cash = 8000

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 80),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 81),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);

    context.exposure.reserved_cash = 20000;

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 1),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);

    context.exposure.reserved_cash = 21000;

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 1),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);
}

// ============================================================
// Test 16: Cash enforcement disabled and sell orders
// ============================================================

void testCashEnforcement()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 0);
    auto context = makeContext();

    // Sell orders do not require cash under current rules.

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 100),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 10),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);

    auto limits = makeLimits();

    limits.enforce_cash_limit = false;

    manager.setLimits(limits);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 10),
            portfolio, context));
}

// ============================================================
// Test 17: Price collar boundaries
// ============================================================

void testPriceCollar()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    // Reference = 100, allowed deviation = 10%.

    for (Price price : {90, 91, 100, 109, 110})
    {
        expectAccepted(
            manager.checkOrder(
                makeOrder(Side::BUY, 10, price),
                portfolio, context));
    }

    for (Price price : {89, 111})
    {
        expectRejected(
            manager.checkOrder(
                makeOrder(Side::BUY, 10, price),
                portfolio, context),
            Reason::PRICE_COLLAR_VIOLATION);

        expectRejected(
            manager.checkOrder(
                makeOrder(Side::SELL, 10, price),
                portfolio, context),
            Reason::PRICE_COLLAR_VIOLATION);
    }

    // Zero deviation permits only the reference price.

    auto limits = makeLimits();

    limits.max_price_deviation = 0;

    manager.setLimits(limits);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 10, 100),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 10, 101),
            portfolio, context),
        Reason::PRICE_COLLAR_VIOLATION);
}

// ============================================================
// Test 18: Invalid reference price
// ============================================================

void testInvalidReferencePrice()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    context.reference_price = 0;

    expectRejected(
        manager.checkOrder(
            makeOrder(),
            portfolio, context),
        Reason::INVALID_REFERENCE_PRICE);

    context.reference_price = -100;

    expectRejected(
        manager.checkOrder(
            makeOrder(),
            portfolio, context),
        Reason::INVALID_REFERENCE_PRICE);
}

// ============================================================
// Test 19: Market order risk price
// ============================================================

void testMarketOrders()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    // Market orders ignore their own price and skip the collar.

    context.reference_price = 0;
    context.estimated_execution_price = 105;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 10, 0, OrderType::MARKET),
            portfolio, context));

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 10, -100, OrderType::MARKET),
            portfolio, context));

    // Risk notional = 100 * 105 = 10500.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 100, 0, OrderType::MARKET),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    Portfolio small_portfolio(1, 1000);

    // Required cash = 10 * 105 = 1050.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 10, 0, OrderType::MARKET),
            small_portfolio, context),
        Reason::INSUFFICIENT_CASH);
}

// ============================================================
// Test 20: Invalid market execution price
// ============================================================

void testInvalidExecutionPrice()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    auto order =
        makeOrder(Side::BUY, 10, 0, OrderType::MARKET);

    context.estimated_execution_price = 0;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INVALID_EXECUTION_PRICE);

    context.estimated_execution_price = -100;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INVALID_EXECUTION_PRICE);

    // Limit orders do not use estimated_execution_price.

    expectAccepted(
        manager.checkOrder(
            makeOrder(),
            portfolio, context));
}

// ============================================================
// Test 21: Deterministic rejection precedence
// ============================================================

void testRejectionPrecedence()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 0);
    auto context = makeContext();

    context.reference_price = 0;
    context.estimated_execution_price = 0;

    auto order =
        makeOrder(Side::BUY, 101, 0, OrderType::MARKET, 2);

    order.status = OrderStatus::RESTING;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INVALID_ORDER);

    order.status = OrderStatus::NEW;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::TRADER_MISMATCH);

    order.trader_id = 1;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INVALID_EXECUTION_PRICE);

    context.estimated_execution_price = 200;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::ORDER_QUANTITY_LIMIT);

    order.quantity = 100;
    order.remaining_quantity = 100;

    context.exposure.outstanding_buy_quantity = 1;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::LONG_POSITION_LIMIT);

    context.exposure.outstanding_buy_quantity = 0;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    context.estimated_execution_price = 100;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INSUFFICIENT_CASH);

    // Cash rejection must precede price collar rejection.

    order.type = OrderType::LIMIT;
    order.price = 100;

    expectRejected(
        manager.checkOrder(order, portfolio, context),
        Reason::INSUFFICIENT_CASH);

    Portfolio funded_portfolio(1, 100000);

    expectRejected(
        manager.checkOrder(order, funded_portfolio, context),
        Reason::INVALID_REFERENCE_PRICE);

    context.reference_price = 100;

    expectAccepted(
        manager.checkOrder(order, funded_portfolio, context));
}

// ============================================================
// Test 22: State preservation
// ============================================================

void testStatePreservation()
{
    RiskManager manager(makeLimits());
    Portfolio portfolio(1, 100000);
    auto context = makeContext();

    createPosition(portfolio, Side::BUY, 20, 100);

    context.exposure.outstanding_buy_quantity = 30;
    context.exposure.outstanding_sell_quantity = 10;
    context.exposure.reserved_cash = 3000;
    context.exposure.active_order_count = 2;

    auto order = makeOrder(Side::BUY, 40, 105);

    const auto cash = portfolio.getCash();
    const auto position = portfolio.getPosition();
    const auto average = portfolio.getAverageEntryPrice();
    const auto realized = portfolio.getRealizedPnL();

    for (int i = 0; i < 1000; ++i)
    {
        expectAccepted(
            manager.checkOrder(order, portfolio, context));

        expectRejected(
            manager.checkOrder(
                makeOrder(Side::BUY, 51),
                portfolio, context),
            Reason::LONG_POSITION_LIMIT);
    }

    assert(portfolio.getCash() == cash);
    assert(portfolio.getPosition() == position);
    assert(portfolio.getAverageEntryPrice() == average);
    assert(portfolio.getRealizedPnL() == realized);

    assert(order.quantity == 40);
    assert(order.remaining_quantity == 40);
    assert(order.price == 105);
    assert(order.status == OrderStatus::NEW);

    assert(context.exposure.outstanding_buy_quantity == 30);
    assert(context.exposure.outstanding_sell_quantity == 10);
    assert(context.exposure.reserved_cash == 3000);
    assert(context.exposure.active_order_count == 2);
    assert(context.reference_price == 100);
    assert(context.estimated_execution_price == 105);

    assert(manager.getLimits().max_order_quantity == 100);
    assert(manager.getLimits().max_long_position == 100);
    assert(manager.getLimits().max_short_position == 100);
    assert(manager.getLimits().max_order_notional == 10000);
    assert(manager.getLimits().max_price_deviation == 0.1);
    assert(manager.getLimits().enforce_cash_limit);
}

// ============================================================
// Test 23: Position addition overflow
// ============================================================

void testPositionOverflow()
{
    RiskManager manager(makeWideLimits());
    Portfolio portfolio(1, MAX_INT);
    auto context = makeContext();

    context.reference_price = 1;

    context.exposure.outstanding_buy_quantity = MAX_INT;

    // MAX_INT + 1 cannot be represented in int64_t.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 1, 1),
            portfolio, context),
        Reason::LONG_POSITION_LIMIT);

    context.exposure.outstanding_buy_quantity = MAX_INT - 1;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 1, 1),
            portfolio, context));

    context.exposure.outstanding_sell_quantity = MAX_INT;

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::SELL, 1, 1),
            portfolio, context),
        Reason::SHORT_POSITION_LIMIT);

    context.exposure.outstanding_sell_quantity = MAX_INT - 1;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::SELL, 1, 1),
            portfolio, context));
}

// ============================================================
// Test 24: Notional multiplication overflow
// ============================================================

void testNotionalOverflow()
{
    RiskManager manager(makeWideLimits());
    Portfolio portfolio(1, MAX_INT);
    auto context = makeContext();

    context.reference_price = 2;

    // MAX_INT * 2 would overflow int64_t.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, MAX_INT, 2),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, MAX_INT / 2, 2),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, MAX_INT / 2 + 1, 2),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    context.reference_price = MAX_INT;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 1, MAX_INT),
            portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 2, MAX_INT),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);
}

// ============================================================
// Test 25: Cash subtraction overflow
// ============================================================

void testCashOverflow()
{
    RiskManager manager(makeWideLimits());

    // Deliberately construct extreme negative cash.
    // This tests RiskManager independently of Exchange.

    Portfolio portfolio(1, MIN_INT);
    auto context = makeContext();

    context.reference_price = 1;
    context.exposure.reserved_cash = MAX_INT;

    // MIN_INT - MAX_INT would overflow.
    // The preliminary comparison must reject first.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 1, 1),
            portfolio, context),
        Reason::INSUFFICIENT_CASH);

    Portfolio funded_portfolio(1, MAX_INT);

    context.exposure.reserved_cash = MAX_INT - 1;

    // Available cash = 1.

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, 1, 1),
            funded_portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, 2, 1),
            funded_portfolio, context),
        Reason::INSUFFICIENT_CASH);
}

// ============================================================
// Test 26: Integer precision beyond 2^53
// ============================================================

void testIntegerPrecision()
{
    constexpr std::int64_t LARGE = 9007199254740992LL;

    auto limits = makeWideLimits();

    limits.max_order_notional = LARGE;

    RiskManager manager(limits);
    Portfolio portfolio(1, MAX_INT);
    auto context = makeContext();

    context.reference_price = 1;

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, LARGE, 1),
            portfolio, context));

    // LARGE and LARGE + 1 may become identical as doubles.
    // Integer arithmetic must distinguish them.

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, LARGE + 1, 1),
            portfolio, context),
        Reason::ORDER_NOTIONAL_LIMIT);

    limits.max_order_notional = MAX_INT;

    manager.setLimits(limits);

    Portfolio cash_portfolio(1, LARGE);

    expectAccepted(
        manager.checkOrder(
            makeOrder(Side::BUY, LARGE, 1),
            cash_portfolio, context));

    expectRejected(
        manager.checkOrder(
            makeOrder(Side::BUY, LARGE + 1, 1),
            cash_portfolio, context),
        Reason::INSUFFICIENT_CASH);
}

// ============================================================
// Test runner
// ============================================================

#define RUN_TEST(test)                          \
    do                                          \
    {                                           \
        test();                                 \
        std::cout << "[PASS] " << #test << '\n'; \
    } while (false)

int main()
{
    RUN_TEST(testDefaultConfiguration);
    RUN_TEST(testInvalidIntegerLimits);
    RUN_TEST(testInvalidFloatingPointLimits);
    RUN_TEST(testSetLimits);

    RUN_TEST(testValidOrders);
    RUN_TEST(testInvalidOrders);
    RUN_TEST(testTraderMismatch);
    RUN_TEST(testQuantityLimit);

    RUN_TEST(testLongPositionLimit);
    RUN_TEST(testShortPositionLimit);
    RUN_TEST(testOutstandingBuyExposure);
    RUN_TEST(testOutstandingSellExposure);

    RUN_TEST(testNotionalLimit);
    RUN_TEST(testCashLimit);
    RUN_TEST(testReservedCash);
    RUN_TEST(testCashEnforcement);

    RUN_TEST(testPriceCollar);
    RUN_TEST(testInvalidReferencePrice);
    RUN_TEST(testMarketOrders);
    RUN_TEST(testInvalidExecutionPrice);

    RUN_TEST(testRejectionPrecedence);
    RUN_TEST(testStatePreservation);

    RUN_TEST(testPositionOverflow);
    RUN_TEST(testNotionalOverflow);
    RUN_TEST(testCashOverflow);
    RUN_TEST(testIntegerPrecision);

    std::cout << "\n====================================\n";
    std::cout << "All 26 RiskManager tests passed!\n";
    std::cout << "====================================\n";

    return 0;
}