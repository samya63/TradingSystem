//this file defines the fundamental data types used throughout the trading system

#pragma once 
#include <cstdint>
namespace trading
{
    using OrderId=std::uint64_t;
    using TraderId=std::uint64_t;
    using TradeId=std::uint64_t;
    using Price=std::int64_t;
    using Quantity=std::int64_t;
    using Cash=std::int64_t;
    using Position=std::int64_t;
    using Timestamp=std::uint64_t;
    using SequenceNumber=std::uint64_t;

    struct PriceLevel
    {
        Price price{0};
        Quantity quantity{0};
    };

    enum class Side:std::uint8_t{BUY,SELL};
    enum class OrderType:std::uint8_t{MARKET, LIMIT};
    enum class OrderStatus:std::uint8_t{NEW,ACCEPTED,RESTING,PARTIALLY_FILLED,FILLED,CANCELLED,REJECTED};


}


