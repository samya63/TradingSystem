#include "orderbook.hpp"
#include <cassert>
#include <iostream>

using namespace trading;

// Helper function to construct orders
Order makeOrder(
    OrderId id,
    Side side,
    Price price,
    Quantity quantity,
    Quantity remaining,
    OrderType type = OrderType::LIMIT)
{
    Order order{};

    order.id = id;
    order.trader_id = 1;
    order.side = side;
    order.price = price;
    order.quantity = quantity;
    order.remaining_quantity = remaining;
    order.type = type;
    order.status = OrderStatus::RESTING;
    order.sequence = id;

    return order;
}

// Insert an order and verify success
void insertChecked(OrderBook& book, const Order& order)
{
    bool success = book.insert(order);
    assert(success);
}

// Remove an order and verify success
void removeChecked(OrderBook& book, OrderId id)
{
    bool success = book.remove(id);
    assert(success);
}

// Populate a standard test book
void populateBook(OrderBook& book)
{
    insertChecked(book, makeOrder(1, Side::BUY, 100, 10, 10));
    insertChecked(book, makeOrder(2, Side::BUY, 102, 20, 20));
    insertChecked(book, makeOrder(3, Side::BUY, 102, 15, 15));

    insertChecked(book, makeOrder(4, Side::SELL, 105, 12, 12));
    insertChecked(book, makeOrder(5, Side::SELL, 104, 8, 8));
    insertChecked(book, makeOrder(6, Side::SELL, 104, 5, 5));
}


// ==================================================
// TEST 1: Empty book
// ==================================================

void testEmptyBook()
{
    OrderBook book;

    assert(book.empty());
    assert(book.orderCount() == 0);

    assert(!book.bestBid());
    assert(!book.bestAsk());
    assert(!book.spread());

    assert(!book.contains(1));
    assert(book.getOrder(1) == nullptr);

    bool removed = book.remove(1);
    assert(!removed);

    assert(book.bidVolumeAt(100) == 0);
    assert(book.askVolumeAt(100) == 0);

    std::cout << "[PASS] Empty book\n";
}


// ==================================================
// TEST 2: Insertion
// ==================================================

void testInsertion()
{
    OrderBook book;
    populateBook(book);

    assert(book.orderCount() == 6);
    assert(!book.empty());

    for (OrderId id = 1; id <= 6; ++id)
    {
        assert(book.contains(id));
        assert(book.getOrder(id) != nullptr);
    }

    std::cout << "[PASS] Insertion\n";
}


// ==================================================
// TEST 3: Invalid orders
// ==================================================

void testInvalidOrders()
{
    OrderBook book;

    Order invalidOrders[] =
    {
        makeOrder(1, Side::BUY, 0, 10, 10),
        makeOrder(2, Side::BUY, -100, 10, 10),
        makeOrder(3, Side::BUY, 100, 0, 0),
        makeOrder(4, Side::BUY, 100, -10, -10),
        makeOrder(5, Side::BUY, 100, 10, 0),
        makeOrder(6, Side::BUY, 100, 10, -5),
        makeOrder(7, Side::BUY, 100, 10, 15),
        makeOrder(8, Side::BUY, 100, 10, 10,
                  OrderType::MARKET)
    };

    for (const auto& order : invalidOrders)
    {
        bool success = book.insert(order);

        assert(!success);
        assert(book.empty());
        assert(book.orderCount() == 0);
        assert(!book.bestBid());
        assert(!book.bestAsk());
        assert(!book.contains(order.id));
    }

    std::cout << "[PASS] Invalid orders\n";
}


// ==================================================
// TEST 4: Duplicate orders
// ==================================================

void testDuplicateOrders()
{
    OrderBook book;

    insertChecked(book, makeOrder(1, Side::BUY, 100, 10, 10));

    bool success = book.insert(
        makeOrder(1, Side::BUY, 200, 50, 50)
    );

    assert(!success);
    assert(book.orderCount() == 1);

    success = book.insert(
        makeOrder(1, Side::SELL, 105, 20, 20)
    );

    assert(!success);
    assert(book.orderCount() == 1);

    const Order* order = book.getOrder(1);

    assert(order != nullptr);
    assert(order->price == 100);
    assert(order->quantity == 10);
    assert(order->remaining_quantity == 10);
    assert(order->side == Side::BUY);

    assert(!book.bestAsk());
    assert(book.bidVolumeAt(200) == 0);

    std::cout << "[PASS] Duplicate orders\n";
}


// ==================================================
// TEST 5: Best prices and spread
// ==================================================

void testBestPrices()
{
    OrderBook book;
    populateBook(book);

    assert(book.bestBid() == 102);
    assert(book.bestAsk() == 104);
    assert(book.spread() == 2);

    OrderBook bidOnly;

    insertChecked(bidOnly,
                  makeOrder(1, Side::BUY, 100, 10, 10));

    assert(bidOnly.bestBid() == 100);
    assert(!bidOnly.bestAsk());
    assert(!bidOnly.spread());

    OrderBook askOnly;

    insertChecked(askOnly,
                  makeOrder(1, Side::SELL, 105, 10, 10));

    assert(!askOnly.bestBid());
    assert(askOnly.bestAsk() == 105);
    assert(!askOnly.spread());

    std::cout << "[PASS] Best prices and spread\n";
}


// ==================================================
// TEST 6: Volume
// ==================================================

void testVolume()
{
    OrderBook book;

    insertChecked(book, makeOrder(1, Side::BUY, 100, 20, 5));
    insertChecked(book, makeOrder(2, Side::BUY, 100, 30, 10));
    insertChecked(book, makeOrder(3, Side::BUY, 100, 15, 15));
    insertChecked(book, makeOrder(4, Side::BUY, 99, 10, 10));

    insertChecked(book, makeOrder(5, Side::SELL, 105, 20, 8));
    insertChecked(book, makeOrder(6, Side::SELL, 105, 10, 4));

    assert(book.bidVolumeAt(100) == 30);
    assert(book.bidVolumeAt(99) == 10);
    assert(book.bidVolumeAt(98) == 0);

    assert(book.askVolumeAt(105) == 12);
    assert(book.askVolumeAt(100) == 0);

    removeChecked(book, 2);

    assert(book.bidVolumeAt(100) == 20);

    removeChecked(book, 5);

    assert(book.askVolumeAt(105) == 4);

    std::cout << "[PASS] Volume calculation\n";
}


// ==================================================
// TEST 7: Removal
// ==================================================

void testRemoval()
{
    OrderBook book;
    populateBook(book);

    removeChecked(book, 2);

    assert(book.orderCount() == 5);
    assert(book.bestBid() == 102);
    assert(book.bestAsk() == 104);
    assert(book.spread() == 2);
    assert(book.bidVolumeAt(102) == 15);
    assert(!book.contains(2));
    assert(book.getOrder(2) == nullptr);

    bool removed = book.remove(2);
    assert(!removed);

    removeChecked(book, 3);

    assert(book.orderCount() == 4);
    assert(book.bestBid() == 100);
    assert(book.bestAsk() == 104);
    assert(book.spread() == 4);
    assert(book.bidVolumeAt(102) == 0);

    removeChecked(book, 5);

    assert(book.orderCount() == 3);
    assert(book.bestBid() == 100);
    assert(book.bestAsk() == 104);
    assert(book.spread() == 4);

    removeChecked(book, 6);

    assert(book.orderCount() == 2);
    assert(book.bestBid() == 100);
    assert(book.bestAsk() == 105);
    assert(book.spread() == 5);

    removeChecked(book, 1);

    assert(book.orderCount() == 1);
    assert(!book.bestBid());
    assert(book.bestAsk() == 105);
    assert(!book.spread());

    removeChecked(book, 4);

    assert(book.empty());
    assert(book.orderCount() == 0);
    assert(!book.bestBid());
    assert(!book.bestAsk());
    assert(!book.spread());

    for (OrderId id = 1; id <= 6; ++id)
    {
        assert(!book.contains(id));
        assert(book.getOrder(id) == nullptr);
    }

    std::cout << "[PASS] Removal\n";
}


// ==================================================
// TEST 8: Order retrieval and pointer stability
// ==================================================

void testGetOrder()
{
    OrderBook book;

    insertChecked(book, makeOrder(1, Side::BUY, 100, 10, 10));

    const Order* original = book.getOrder(1);

    assert(original != nullptr);
    assert(original->id == 1);
    assert(original->price == 100);

    // Insert 10,000 additional orders.
    for (OrderId id = 2; id <= 10001; ++id)
    {
        Price price = 100 + static_cast<Price>(id % 100);

        insertChecked(
            book,
            makeOrder(id, Side::BUY, price, 10, 10)
        );
    }

    assert(book.orderCount() == 10001);
    assert(book.getOrder(1) == original);
    assert(original->quantity == 10);

    // Remove other orders.
    for (OrderId id = 2; id <= 5001; ++id)
    {
        removeChecked(book, id);
    }

    assert(book.orderCount() == 5001);
    assert(book.getOrder(1) == original);
    assert(original->price == 100);

    removeChecked(book, 1);

    // original is now dangling. Do not dereference it.
    assert(book.getOrder(1) == nullptr);
    assert(!book.contains(1));

    std::cout << "[PASS] Order retrieval and pointer stability\n";
}


// ==================================================
// TEST 9: Clear and reuse
// ==================================================

void testClear()
{
    OrderBook book;
    populateBook(book);

    book.clear();

    assert(book.empty());
    assert(book.orderCount() == 0);

    assert(!book.bestBid());
    assert(!book.bestAsk());
    assert(!book.spread());

    assert(book.bidVolumeAt(102) == 0);
    assert(book.askVolumeAt(104) == 0);

    for (OrderId id = 1; id <= 6; ++id)
    {
        assert(!book.contains(id));
        assert(book.getOrder(id) == nullptr);
    }

    // Reuse an old order ID.
    insertChecked(book, makeOrder(1, Side::SELL, 110, 20, 20));

    assert(book.orderCount() == 1);
    assert(book.bestAsk() == 110);
    assert(book.askVolumeAt(110) == 20);

    book.clear();
    book.clear();

    assert(book.empty());
    assert(book.orderCount() == 0);

    std::cout << "[PASS] Clear and reuse\n";
}


// ==================================================
// TEST 10: Crossed book
// ==================================================

void testCrossedBook()
{
    OrderBook book;

    insertChecked(book, makeOrder(1, Side::BUY, 105, 10, 10));
    insertChecked(book, makeOrder(2, Side::SELL, 100, 10, 10));

    assert(book.bestBid() == 105);
    assert(book.bestAsk() == 100);
    assert(book.spread() == -5);
    assert(book.orderCount() == 2);

    std::cout << "[PASS] Crossed book\n";
}


// ==================================================
// MAIN
// ==================================================

int main()
{
    std::cout << "Running OrderBook tests...\n\n";

    testEmptyBook();
    testInsertion();
    testInvalidOrders();
    testDuplicateOrders();
    testBestPrices();
    testVolume();
    testRemoval();
    testGetOrder();
    testClear();
    testCrossedBook();

    std::cout << "\nAll 10 OrderBook tests passed!\n";

    return 0;
}