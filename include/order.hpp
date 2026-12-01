#pragma once
#include "types.hpp"
namespace trading{
struct Order
{
    
    OrderId id{0};
    TraderId trader_id{0};    
    Price price{0};
    Quantity quantity{0};
    Quantity remaining_quantity{0};//Quantity yet to be executed
    Timestamp timestamp{0};//Order arrival time
    SequenceNumber sequence{0};// order arrival priority
    
    Side side{Side::BUY};//BUY/SELL
    OrderStatus status{OrderStatus::NEW};
    OrderType type{OrderType::LIMIT};//MARKET or LIMIT

    

    bool isBuy() const
    {
        return (side==Side::BUY);
    }

    bool isSell() const
    {
        return (side==Side::SELL);
    }

    bool isLimit() const
    {
        return (type==OrderType::LIMIT);
    }

    bool isMarket() const
    {
        return (type==OrderType::MARKET);
    }

    bool isFilled() const
    {
        return (remaining_quantity==0);
    }

    trading::Quantity filledQuantity() const
    {
        return (quantity-remaining_quantity);
    }
};
}

