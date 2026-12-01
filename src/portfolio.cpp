#include "portfolio.hpp"

namespace trading
{
    Portfolio:: Portfolio(TraderId id,Cash initial_cash):
    trader_id{id},
    initial_cash{initial_cash},
    cash{initial_cash},
    position{0},
    avg_entry_price{0.0},
    realized_pnl{0.0}
    {}

    TraderId Portfolio::getTraderId() const
    {
        return trader_id;
    }

    Cash Portfolio::getInitialCash() const
    {
        return initial_cash;
    }

    Position Portfolio::getPosition() const
    {
        return position;
    }

    Cash Portfolio::getCash() const
    {
        return cash;
    }

    double Portfolio::getAverageEntryPrice() const
    {
        return avg_entry_price;
    }

    double Portfolio::getRealizedPnL() const
    {
        return realized_pnl;
    }

    bool Portfolio::isLong() const
    {
        return position>0;
    }

    bool Portfolio::isShort() const
    {
        return position<0;
    }

    bool Portfolio::isFlat() const
    {
        return position==0;
    }

    Cash Portfolio::getEquity(Price mark_price) const
    {
        return (cash+position*mark_price);
    }

    double Portfolio::getUnrealizedPnL(Price mark_price) const
    {
        return position*(mark_price-avg_entry_price);
    }

    double Portfolio::getTotalPnL(Price mark_price) const
    {
        return getEquity(mark_price)-initial_cash;

    }

    bool Portfolio::applyTrade(const Trade& trade)
    {
        if(trader_id==trade.buyer_id && trader_id==trade.seller_id)
        return true;
        if(isFlat())
        {
            if(trader_id==trade.buyer_id)
            {
                position+=trade.quantity;
                cash-=trade.notional();
                avg_entry_price=trade.price;
            }
            else if(trader_id==trade.seller_id)
            {
                position-=trade.quantity;
                cash+=trade.notional();
                avg_entry_price=trade.price;
            }
            else
            return false;
        }
        else if(isLong())
        {
            if(trader_id==trade.buyer_id)
            {
                avg_entry_price=(avg_entry_price*position+trade.notional())/(trade.quantity+position);
                position+=trade.quantity;
                cash-=trade.notional();                
            }
            else if(trader_id==trade.seller_id)
            {
                if(trade.quantity<=position)
                {
                    position-=trade.quantity;
                    cash+=trade.notional();
                    realized_pnl+=trade.quantity*(trade.price-avg_entry_price);
                }
                else
                {
                    realized_pnl=getTotalPnL(trade.price);
                    position-=trade.quantity;
                    cash+=trade.notional();
                    avg_entry_price=trade.price;
                }
            }
            else
            return false;

        }
        else
        {
            if(trader_id==trade.seller_id)
            {
                avg_entry_price=(avg_entry_price*(-position)+trade.notional())/(trade.quantity-position);
                position-=trade.quantity;
                cash+=trade.notional();                
            }
            else if(trader_id==trade.buyer_id)
            {
                if(trade.quantity<=-position)
                {
                    position+=trade.quantity;
                    cash-=trade.notional();
                    realized_pnl-=trade.quantity*(trade.price-avg_entry_price);
                }
                else
                {
                    realized_pnl=getTotalPnL(trade.price);
                    position+=trade.quantity;
                    cash-=trade.notional();
                    avg_entry_price=trade.price;
                }
            }
            else return false;

        }
        if(position==0)
        avg_entry_price=0;
        return true;
    }
}