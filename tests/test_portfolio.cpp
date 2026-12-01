#include "portfolio.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
#include <algorithm>

using namespace trading;

constexpr TraderId TRADER = 1;
constexpr TraderId OTHER = 2;
constexpr Cash INITIAL_CASH = 10000;
constexpr double EPS = 1e-7;

// ============================================================
// Helper functions
// ============================================================

bool approximatelyEqual(double a, double b)
{
    return std::abs(a - b) <=
           EPS * std::max({1.0, std::abs(a), std::abs(b)});
}

Trade makeTrade(
    TraderId buyer,
    TraderId seller,
    Price price,
    Quantity quantity)
{
    static TradeId next_id = 1;

    Trade trade{};

    trade.id = next_id++;
    trade.buyer_id = buyer;
    trade.seller_id = seller;
    trade.buy_order_id = 2 * trade.id;
    trade.sell_order_id = 2 * trade.id + 1;
    trade.price = price;
    trade.quantity = quantity;
    trade.sequence = trade.id;
    trade.timestamp = trade.id;

    return trade;
}

void applyChecked(Portfolio& p, const Trade& trade)
{
    bool success = p.applyTrade(trade);
    assert(success);
}

void buy(Portfolio& p, Price price, Quantity quantity)
{
    applyChecked(
        p,
        makeTrade(p.getTraderId(), OTHER, price, quantity)
    );
}

void sell(Portfolio& p, Price price, Quantity quantity)
{
    applyChecked(
        p,
        makeTrade(OTHER, p.getTraderId(), price, quantity)
    );
}

// ============================================================
// Portfolio invariants
// ============================================================

void checkInvariants(const Portfolio& p, Price mark)
{
    Cash cash = p.getCash();
    Position position = p.getPosition();

    double avg = p.getAverageEntryPrice();
    double realized = p.getRealizedPnL();
    double unrealized = p.getUnrealizedPnL(mark);
    double total = p.getTotalPnL(mark);

    Cash equity = p.getEquity(mark);

    // Equity identity
    assert(equity == cash + position * mark);

    // Unrealized P&L identity
    assert(approximatelyEqual(
        unrealized,
        position * (mark - avg)
    ));

    // Total P&L identities
    assert(approximatelyEqual(
        total,
        realized + unrealized
    ));

    assert(approximatelyEqual(
        total,
        equity - p.getInitialCash()
    ));

    // Mark-independent accounting identity
    assert(approximatelyEqual(
        realized,
        cash - p.getInitialCash() + position * avg
    ));

    // Position helpers
    assert(p.isLong() == (position > 0));
    assert(p.isShort() == (position < 0));
    assert(p.isFlat() == (position == 0));

    // Flat portfolio invariants
    if (position == 0)
    {
        assert(approximatelyEqual(avg, 0));
        assert(approximatelyEqual(unrealized, 0));
        assert(approximatelyEqual(total, realized));
    }
    else
    {
        assert(avg > 0);
    }

    assert(std::isfinite(avg));
    assert(std::isfinite(realized));
    assert(std::isfinite(unrealized));
    assert(std::isfinite(total));
}

void checkState(
    const Portfolio& p,
    Cash expected_cash,
    Position expected_position,
    double expected_avg,
    double expected_realized)
{
    assert(p.getCash() == expected_cash);
    assert(p.getPosition() == expected_position);

    assert(approximatelyEqual(
        p.getAverageEntryPrice(),
        expected_avg
    ));

    assert(approximatelyEqual(
        p.getRealizedPnL(),
        expected_realized
    ));

    checkInvariants(p, 50);
    checkInvariants(p, 100);
    checkInvariants(p, 150);
    checkInvariants(p, 200);
}

// ============================================================
// Test 1: Initialization
// ============================================================

void testInitialization()
{
    Portfolio p(TRADER, INITIAL_CASH);

    assert(p.getTraderId() == TRADER);
    assert(p.getInitialCash() == INITIAL_CASH);

    checkState(p, 10000, 0, 0, 0);

    std::cout << "[PASS] Initialization\n";
}

// ============================================================
// Test 2: Open long
// ============================================================

void testOpenLong()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);

    checkState(p, 9000, 10, 100, 0);

    std::cout << "[PASS] Open long\n";
}

// ============================================================
// Test 3: Open short
// ============================================================

void testOpenShort()
{
    Portfolio p(TRADER, INITIAL_CASH);

    sell(p, 100, 10);

    checkState(p, 11000, -10, 100, 0);

    std::cout << "[PASS] Open short\n";
}

// ============================================================
// Test 4: Increase long
// ============================================================

void testIncreaseLong()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    buy(p, 120, 10);

    checkState(p, 7800, 20, 110, 0);

    std::cout << "[PASS] Increase long\n";
}

// ============================================================
// Test 5: Increase short
// ============================================================

void testIncreaseShort()
{
    Portfolio p(TRADER, INITIAL_CASH);

    sell(p, 100, 10);
    sell(p, 120, 10);

    checkState(p, 12200, -20, 110, 0);

    std::cout << "[PASS] Increase short\n";
}

// ============================================================
// Test 6: Partially close long
// ============================================================

void testPartialCloseLong()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    sell(p, 120, 4);

    checkState(p, 9480, 6, 100, 80);

    std::cout << "[PASS] Partial close long\n";
}

// ============================================================
// Test 7: Partially close short
// ============================================================

void testPartialCloseShort()
{
    Portfolio p(TRADER, INITIAL_CASH);

    sell(p, 100, 10);
    buy(p, 80, 4);

    checkState(p, 10680, -6, 100, 80);

    std::cout << "[PASS] Partial close short\n";
}

// ============================================================
// Test 8: Completely close long
// ============================================================

void testCloseLong()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    sell(p, 120, 10);

    checkState(p, 10200, 0, 0, 200);

    std::cout << "[PASS] Close long\n";
}

// ============================================================
// Test 9: Completely close short
// ============================================================

void testCloseShort()
{
    Portfolio p(TRADER, INITIAL_CASH);

    sell(p, 100, 10);
    buy(p, 80, 10);

    checkState(p, 10200, 0, 0, 200);

    std::cout << "[PASS] Close short\n";
}

// ============================================================
// Test 10: Reverse long to short
// ============================================================

void testLongToShort()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    sell(p, 120, 15);

    checkState(p, 10800, -5, 120, 200);

    std::cout << "[PASS] Long to short\n";
}

// ============================================================
// Test 11: Reverse short to long
// ============================================================

void testShortToLong()
{
    Portfolio p(TRADER, INITIAL_CASH);

    sell(p, 100, 10);
    buy(p, 80, 15);

    checkState(p, 9800, 5, 80, 200);

    std::cout << "[PASS] Short to long\n";
}

// ============================================================
// Test 12: Unrelated trade
// ============================================================

void testUnrelatedTrade()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);

    Trade trade = makeTrade(3, 4, 150, 20);

    bool success = p.applyTrade(trade);

    assert(!success);

    checkState(p, 9000, 10, 100, 0);

    std::cout << "[PASS] Unrelated trade\n";
}

// ============================================================
// Test 13: Self-trading
// ============================================================

void testSelfTrade()
{
    Portfolio p(TRADER, INITIAL_CASH);

    // Self-trade while flat
    applyChecked(p, makeTrade(TRADER, TRADER, 120, 5));

    checkState(p, 10000, 0, 0, 0);

    // Self-trade while long
    buy(p, 100, 10);

    applyChecked(p, makeTrade(TRADER, TRADER, 120, 5));

    checkState(p, 9000, 10, 100, 0);

    // Self-trade while short
    sell(p, 100, 20);

    applyChecked(p, makeTrade(TRADER, TRADER, 80, 5));

    checkState(p, 11000, -10, 100, 0);

    // Order ID must not be confused with trader ID
    Trade normal = makeTrade(TRADER, OTHER, 100, 5);
    normal.sell_order_id = TRADER;

    applyChecked(p, normal);

    checkState(p, 10500, -5, 100, 0);

    std::cout << "[PASS] Self-trade\n";
}

// ============================================================
// Test 14: Fractional average entry price
// ============================================================

void testFractionalAverage()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 2);
    buy(p, 101, 1);

    checkState(
        p,
        9699,
        3,
        301.0 / 3.0,
        0
    );

    sell(p, 110, 1);

    checkState(
        p,
        9809,
        2,
        301.0 / 3.0,
        29.0 / 3.0
    );

    sell(p, 110, 2);

    checkState(p, 10029, 0, 0, 29);

    std::cout << "[PASS] Fractional average price\n";
}

// ============================================================
// Test 15: Negative equity
// ============================================================

void testNegativeEquity()
{
    Portfolio p(TRADER, 1000);

    sell(p, 100, 10);

    assert(p.getCash() == 2000);
    assert(p.getPosition() == -10);

    assert(p.getEquity(250) == -500);

    assert(approximatelyEqual(
        p.getUnrealizedPnL(250), -1500
    ));

    assert(approximatelyEqual(
        p.getTotalPnL(250), -1500
    ));

    checkInvariants(p, 250);

    std::cout << "[PASS] Negative equity\n";
}

// ============================================================
// Test 16: Realized losses
// ============================================================

void testRealizedLoss()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    sell(p, 80, 10);

    checkState(p, 9800, 0, 0, -200);

    sell(p, 100, 10);
    buy(p, 120, 10);

    checkState(p, 9600, 0, 0, -400);

    std::cout << "[PASS] Realized losses\n";
}

// ============================================================
// Test 17: Multiple mark prices
// ============================================================

void testMultipleMarkPrices()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);

    assert(approximatelyEqual(
        p.getUnrealizedPnL(80), -200
    ));

    assert(approximatelyEqual(
        p.getUnrealizedPnL(100), 0
    ));

    assert(approximatelyEqual(
        p.getUnrealizedPnL(120), 200
    ));

    assert(p.getEquity(80) == 9800);
    assert(p.getEquity(100) == 10000);
    assert(p.getEquity(120) == 10200);

    // Querying different marks must not change state
    checkState(p, 9000, 10, 100, 0);

    sell(p, 100, 20);

    assert(approximatelyEqual(
        p.getUnrealizedPnL(80), 200
    ));

    assert(approximatelyEqual(
        p.getUnrealizedPnL(120), -200
    ));

    checkState(p, 11000, -10, 100, 0);

    std::cout << "[PASS] Multiple mark prices\n";
}

// ============================================================
// Test 18: Comprehensive trade sequence
// ============================================================

void testMultipleReversals()
{
    Portfolio p(TRADER, INITIAL_CASH);

    buy(p, 100, 10);
    checkState(p, 9000, 10, 100, 0);

    buy(p, 120, 10);
    checkState(p, 7800, 20, 110, 0);

    sell(p, 130, 5);
    checkState(p, 8450, 15, 110, 100);

    sell(p, 120, 20);
    checkState(p, 10850, -5, 120, 250);

    sell(p, 100, 5);
    checkState(p, 11350, -10, 110, 250);

    buy(p, 90, 4);
    checkState(p, 10990, -6, 110, 330);

    buy(p, 100, 10);
    checkState(p, 9990, 4, 100, 390);

    sell(p, 110, 4);
    checkState(p, 10430, 0, 0, 430);

    std::cout << "[PASS] Multiple reversals\n";
}

// ============================================================
// Test 19: Buyer-seller conservation
// ============================================================

void testConservation()
{
    Portfolio p1(1, 10000);
    Portfolio p2(2, 10000);

    Trade t1 = makeTrade(1, 2, 100, 10);

    applyChecked(p1, t1);
    applyChecked(p2, t1);

    checkState(p1, 9000, 10, 100, 0);
    checkState(p2, 11000, -10, 100, 0);

    assert(p1.getCash() + p2.getCash() == 20000);
    assert(p1.getPosition() + p2.getPosition() == 0);

    Trade t2 = makeTrade(2, 1, 120, 15);

    applyChecked(p1, t2);
    applyChecked(p2, t2);

    checkState(p1, 10800, -5, 120, 200);
    checkState(p2, 9200, 5, 120, -200);

    assert(p1.getCash() + p2.getCash() == 20000);
    assert(p1.getPosition() + p2.getPosition() == 0);

    for (Price mark : {50, 100, 150, 200})
    {
        assert(
            p1.getEquity(mark) +
            p2.getEquity(mark) == 20000
        );

        assert(approximatelyEqual(
            p1.getTotalPnL(mark) +
            p2.getTotalPnL(mark),
            0
        ));
    }

    std::cout << "[PASS] Cash and inventory conservation\n";
}

// ============================================================
// Test 20: Randomized stress test
// ============================================================

void testRandomized()
{
    constexpr int NUM_TRADES = 100000;

    Portfolio p1(1, 1000000);
    Portfolio p2(2, 1000000);

    std::mt19937 rng(42);

    std::uniform_int_distribution<int> price_dist(50, 200);
    std::uniform_int_distribution<int> quantity_dist(1, 100);
    std::uniform_int_distribution<int> side_dist(0, 1);

    Cash expected_cash = 1000000;
    Position expected_position = 0;

    for (int i = 0; i < NUM_TRADES; ++i)
    {
        Price price = price_dist(rng);
        Quantity quantity = quantity_dist(rng);

        bool p1_buys = side_dist(rng) == 0;

        TraderId buyer = p1_buys ? 1 : 2;
        TraderId seller = p1_buys ? 2 : 1;

        Trade trade = makeTrade(
            buyer,
            seller,
            price,
            quantity
        );

        applyChecked(p1, trade);
        applyChecked(p2, trade);

        // Independent cash and inventory tracking
        if (p1_buys)
        {
            expected_cash -= price * quantity;
            expected_position += quantity;
        }
        else
        {
            expected_cash += price * quantity;
            expected_position -= quantity;
        }

        assert(p1.getCash() == expected_cash);
        assert(p1.getPosition() == expected_position);

        // Conservation
        assert(
            p1.getCash() + p2.getCash() == 2000000
        );

        assert(
            p1.getPosition() + p2.getPosition() == 0
        );

        Price mark = price_dist(rng);

        checkInvariants(p1, mark);
        checkInvariants(p2, mark);

        assert(
            p1.getEquity(mark) +
            p2.getEquity(mark) == 2000000
        );

        assert(approximatelyEqual(
            p1.getTotalPnL(mark) +
            p2.getTotalPnL(mark),
            0
        ));
    }

    // Liquidate both portfolios
    Position position = p1.getPosition();

    if (position != 0)
    {
        Trade liquidation = makeTrade(
            position > 0 ? 2 : 1,
            position > 0 ? 1 : 2,
            100,
            position > 0 ? position : -position
        );

        applyChecked(p1, liquidation);
        applyChecked(p2, liquidation);
    }

    assert(p1.isFlat());
    assert(p2.isFlat());

    checkInvariants(p1, 100);
    checkInvariants(p2, 100);

    assert(p1.getCash() + p2.getCash() == 2000000);

    assert(approximatelyEqual(
        p1.getRealizedPnL() +
        p2.getRealizedPnL(),
        0
    ));

    std::cout << "[PASS] Randomized stress test ("
              << NUM_TRADES << " trades)\n";
}

// ============================================================
// Main
// ============================================================

int main()
{
    std::cout << "========================================\n";
    std::cout << "        PORTFOLIO TEST SUITE\n";
    std::cout << "========================================\n\n";

    testInitialization();
    testOpenLong();
    testOpenShort();
    testIncreaseLong();
    testIncreaseShort();
    testPartialCloseLong();
    testPartialCloseShort();
    testCloseLong();
    testCloseShort();
    testLongToShort();
    testShortToLong();
    testUnrelatedTrade();
    testSelfTrade();
    testFractionalAverage();
    testNegativeEquity();
    testRealizedLoss();
    testMultipleMarkPrices();
    testMultipleReversals();
    testConservation();
    testRandomized();

    std::cout << "\n========================================\n";
    std::cout << "       ALL 20 TESTS PASSED\n";
    std::cout << "========================================\n";

    return 0;
}