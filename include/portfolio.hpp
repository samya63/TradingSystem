//Portfolio represents the financial state o single trader in single asset exchange
#pragma once
#include "types.hpp"
#include "trade.hpp"
namespace trading{

class Portfolio
{
    TraderId trader_id;
    Cash initial_cash;
    Cash cash;
    Position position;
    double avg_entry_price;
    double realized_pnl;

    public:

    Portfolio(TraderId id,Cash initial_cash);
    bool applyTrade(const Trade& trade);
    TraderId getTraderId() const;
    Cash getCash() const;
    Cash getInitialCash() const;
    Position getPosition() const;
    double getAverageEntryPrice() const;
    double getRealizedPnL() const;
    double getUnrealizedPnL(Price mark_price) const;
    double getTotalPnL(Price mark_price) const;
    Cash getEquity(Price mark_price) const;
    bool isLong() const;
    bool isShort() const;
    bool isFlat() const;






};
}