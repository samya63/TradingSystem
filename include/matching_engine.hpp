#pragma once
#include "types.hpp"
#include "order.hpp"
#include "trade.hpp"
#include "orderbook.hpp"
#include <vector>

namespace trading
{
    struct MatchResult//stores result of single incoming order submission
    {
        OrderId order_id{0};
        OrderStatus status{OrderStatus::NEW};
        Quantity filled_quantity{0};
        Quantity remaining_quantity{0};
        std::vector<Trade> trades{};
    };

    class MatchingEngine
    {
        OrderBook book{};
        TradeId next_trade_id{1};//generates unique trade IDs
        SequenceNumber next_sequence{1};//sequence number of event (not necessarily Trade)

        bool isValidOrder(const Order& order) const;
        bool canMatch(const Order& incoming,const Order& resting) const;
        Trade executeTrade(Order& incoming,Order& resting);
        void matchBuy(Order& incoming,MatchResult& result);
        void matchSell(Order& incoming,MatchResult& result);

        

        public:

        MatchingEngine()=default;

        MatchResult processOrder(Order order);
        bool cancelOrder(OrderId id);
        const OrderBook& getOrderBook() const;







    };
}