#pragma once
#include "types.hpp"

namespace trading
{
struct Trade
{
    TradeId id{0};
    OrderId buy_order_id{0};
    OrderId sell_order_id{0};
    TraderId buyer_id{0};
    TraderId seller_id{0};
    Price price{0};
    Quantity quantity{0};
    Timestamp timestamp{0};
    SequenceNumber sequence{0};//execution sequence number
    Side aggressor_side{Side::BUY};//side of incoming order that triggered the trade(TAKER)

    Cash notional() const
    {
        return (quantity*price);
    }

    bool isBuyAggressor() const
    {
        return aggressor_side==Side::BUY;
    }

    bool isSellAggressor() const
    {
        return aggressor_side==Side::SELL;
    }

};
}