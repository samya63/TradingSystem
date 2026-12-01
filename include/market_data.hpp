#pragma once

#include "types.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace trading
{
    class Exchange;

    struct MarketSnapshot
    {
        std::optional<Price> best_bid;
        std::optional<Price> best_ask;
        std::optional<Price> spread;
        std::optional<long double> mid_price;
        std::vector<PriceLevel> bids;
        std::vector<PriceLevel> asks;
        std::optional<double> imbalance;
        std::optional<Price> last_trade_price;
        Timestamp timestamp{0};
    };

    class MarketData
    {
    public:
        // Capture the current state using the caller's simulation timestamp.
        // Depth limits each side independently and does not affect the quotes.
        // Imbalance uses only the returned levels and is absent at zero volume.
        // Throws std::overflow_error if a returned level cannot fit in Quantity.
        static MarketSnapshot snapshot(const Exchange& exchange,
                                       Timestamp timestamp,
                                       std::size_t depth);
    };
}
