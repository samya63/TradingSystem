#pragma once
#include "order.hpp"
#include "types.hpp"
#include <map>
#include<list>
#include<unordered_map>
#include<optional>
#include<cstddef>
#include<functional>
#include<vector>

namespace trading
{
    struct OrderLocation
    {        
        Price price{0};
        std::list<Order>::iterator it{};
        Side side{Side::BUY};

    };
    class OrderBook
    {
        friend class MatchingEngine;
        
        std::map<Price,std::list<Order>> AskBook{};//askbook
        std::map<Price,std::list<Order>,std::greater<Price>> BidBook{};//bidbook
        std::unordered_map<OrderId,OrderLocation> OrderIndex{};//orderindex

        Order* frontBid();
        Order* frontAsk();

        public:
        OrderBook() = default;
        //need to delte copy constr otherwise on copying iterators refer to first book
        OrderBook(const OrderBook&)=delete;
        OrderBook& operator=(const OrderBook&) = delete;

        bool insert(const Order& order);
        bool remove(OrderId id);
        bool contains(OrderId id) const;
        const  Order* getOrder(OrderId id) const;
        std::optional<Price> bestBid() const;
        std::optional<Price> bestAsk() const;
        std::optional<Price> spread() const;
        Quantity bidVolumeAt(Price price) const;
        Quantity askVolumeAt(Price price) const;
        // Returns up to max_levels aggregated price levels, best price first.
        std::vector<PriceLevel> depth(Side side, std::size_t max_levels) const;
        std::size_t orderCount() const;//numebr of resting orders
        bool empty() const;
        void clear();
        std::optional<Price> estimateMarketBuyPrice(Quantity) const;
    

    };
}
