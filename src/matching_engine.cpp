#include "matching_engine.hpp"
#include <algorithm>
namespace trading
{
    //verifies fresh order 
    bool MatchingEngine::isValidOrder(const Order& order) const
    {
        if(((order.type==OrderType::LIMIT)&&order.price<=0) || 
            order.quantity<=0||
            order.status!=OrderStatus::NEW||
            (!order.isBuy() && !order.isSell())||
            (!order.isMarket() && !order.isLimit())||
            order.quantity!=order.remaining_quantity)
            return false;
        if(book.contains(order.id))
        return false;
        return true;
        

    }

    //determine whether incoming order can match against a resting order
    bool MatchingEngine::canMatch(const Order& incoming, const Order& resting) const
    {
        if(incoming.side==resting.side || incoming.remaining_quantity<=0 || resting.remaining_quantity<=0)
        return false;
        if(incoming.type==OrderType::MARKET)
        return true;
        if(incoming.side==Side::BUY)
        {
            if(incoming.price>=resting.price)
            return true;
        }
        else
        {
            if(incoming.price<=resting.price)
            return true;
        }
        return false;
        

    }

    Trade MatchingEngine::executeTrade(Order& incoming,Order& resting)
    {
        Trade t{};
        t.id=next_trade_id++;
        if(incoming.side==Side::BUY)
        {
            t.buy_order_id=incoming.id;
            t.buyer_id=incoming.trader_id;
            t.sell_order_id=resting.id;
            t.seller_id=resting.trader_id;
            t.aggressor_side=Side::BUY;
        }
        else
        {
            t.buy_order_id=resting.id;
            t.buyer_id=resting.trader_id;
            t.sell_order_id=incoming.id;
            t.seller_id=incoming.trader_id;
            t.aggressor_side=Side::SELL;
        }
        t.sequence=next_sequence++;
        t.timestamp=incoming.timestamp;
        t.quantity=std::min(incoming.remaining_quantity,resting.remaining_quantity);
        t.price=resting.price;
        incoming.remaining_quantity-=t.quantity;
        resting.remaining_quantity-=t.quantity;
        if(incoming.remaining_quantity==0)
            incoming.status=OrderStatus::FILLED;
        else
            incoming.status=OrderStatus::PARTIALLY_FILLED;
        if(resting.remaining_quantity==0)
            resting.status=OrderStatus::FILLED;
        else
            resting.status=OrderStatus::PARTIALLY_FILLED;
        

        return t;

    }

    void MatchingEngine::matchBuy(Order& incoming,MatchResult& result)
    {
        while(incoming.status!=OrderStatus::FILLED)
        {
            auto fa=book.frontAsk();
            if(!fa)
            break;
            if(!canMatch(incoming,*fa))
            break;
            result.trades.push_back(executeTrade(incoming,*fa));
            if((*fa).isFilled())
            book.remove((*fa).id);
        }
    }

    void MatchingEngine::matchSell(Order& incoming,MatchResult& result)
    {
        while(incoming.status!=OrderStatus::FILLED)
        {
            auto fb=book.frontBid();
            if(!fb)
            break;
            if(!canMatch(incoming,*fb))
            break;
            result.trades.push_back(executeTrade(incoming,*fb));
            if((*fb).isFilled())
            book.remove((*fb).id);
        }
    }

    MatchResult MatchingEngine::processOrder(Order order)
    {
        
        if(!isValidOrder(order))
        return {order.id,OrderStatus::REJECTED,0,order.remaining_quantity,std::vector<Trade>{}};

        MatchResult r{order.id};

        order.status=OrderStatus::ACCEPTED;
        if(order.side==Side::BUY)
        matchBuy(order,r);
        else
        matchSell(order,r);

        r.filled_quantity=order.filledQuantity();
        r.remaining_quantity=order.remaining_quantity;

        if(order.type==OrderType::MARKET)
        {
            if(!order.isFilled())
            r.status=OrderStatus::CANCELLED;
            else
            r.status=OrderStatus::FILLED;
            return r;
        }

        if(order.status==OrderStatus::ACCEPTED)
        {
            order.status=OrderStatus::RESTING;
            book.insert(order);
        }
        else if(order.status==OrderStatus::PARTIALLY_FILLED)
        {
            book.insert(order);
        }
        r.status=order.status;
        return r;       

    }

    bool MatchingEngine::cancelOrder(OrderId id)
    {
        return(book.remove(id));
    }

    const OrderBook& MatchingEngine:: getOrderBook() const
    {
        return book;
    }
}