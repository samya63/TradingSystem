#include "market_data.hpp"
#include "exchange.hpp"

#include <numeric>

namespace trading
{
    MarketSnapshot MarketData::snapshot(const Exchange& exchange,
                                        Timestamp timestamp,
                                        std::size_t depth)
    {
        const auto& book = exchange.getOrderBook();
        MarketSnapshot result;
        result.timestamp = timestamp;
        result.best_bid = book.bestBid();
        result.best_ask = book.bestAsk();
        result.last_trade_price = exchange.getLastTradePrice();

        if(result.best_bid && result.best_ask)
        {
            result.spread = *result.best_ask - *result.best_bid;
            result.mid_price = std::midpoint(static_cast<long double>(*result.best_bid),
                                             static_cast<long double>(*result.best_ask));
        }

        result.bids = book.depth(Side::BUY, depth);
        result.asks = book.depth(Side::SELL, depth);

        const auto addQuantity = [](long double total, const PriceLevel& level)
        {
            return total + level.quantity;
        };
        const auto bid_volume = std::accumulate(result.bids.begin(), result.bids.end(),
                                                0.0L, addQuantity);
        const auto ask_volume = std::accumulate(result.asks.begin(), result.asks.end(),
                                                0.0L, addQuantity);
        const auto total_volume = bid_volume + ask_volume;
        if(total_volume > 0.0L)
            result.imbalance = static_cast<double>((bid_volume - ask_volume) / total_volume);

        return result;
    }
}
