#include "order_manager.hpp"

namespace trading
{
    void OrderManager::reserveExposure(const Order& order, Price reservation_price)
    {
        auto& state = trader_states[order.trader_id];
        state.active_orders.insert(order.id);

        auto& exposure = state.exposure;
        if(order.isBuy())
        {
            exposure.outstanding_buy_quantity += order.remaining_quantity;
            exposure.reserved_cash += order.remaining_quantity * reservation_price;
        }
        else
        {
            exposure.outstanding_sell_quantity += order.remaining_quantity;
        }
    }

    void OrderManager::releaseExposure(const OrderRecord& record,Quantity quantity)
    {
        auto& state = trader_states.at(record.order.trader_id);
        auto& te = state.exposure;
        if(record.order.isBuy())
        {
            te.outstanding_buy_quantity-=quantity;
            te.reserved_cash-=quantity*record.reservation_price;
        }
        if(record.order.isSell())
        te.outstanding_sell_quantity-=quantity;
        if(record.order.remaining_quantity==quantity)
            state.active_orders.erase(record.order.id);
    }


    void OrderManager::applyFill(OrderRecord& record, Price price, Quantity quantity)
    {
        releaseExposure(record,quantity);
        record.order.remaining_quantity-=quantity;
        record.executed_notional+=quantity*price;
        if(record.order.remaining_quantity==0)
        record.order.status=OrderStatus::FILLED;
        else
        record.order.status=OrderStatus::PARTIALLY_FILLED;

    }
    
    bool OrderManager::registerOrder(const Order& order)
    {
        auto it=orders.find(order.id);
        if(it!=orders.end() || order.status!=OrderStatus::NEW)
        return false;
        orders[order.id]={order};
        return true;
    }

    bool OrderManager::acceptOrder(OrderId id,Price reservation_price)
    {
        auto it=orders.find(id);
        if(it==orders.end() ||
        it->second.order.status!=OrderStatus::NEW ||
        it->second.order.quantity<=0 ||
        it->second.order.quantity!=it->second.order.remaining_quantity ||
        !(it->second.order.isBuy() || it->second.order.isSell() ) ||
        !(it->second.order.isLimit() || it->second.order.isMarket()) ||
        (it->second.order.isLimit() && it->second.order.price<=0) ||
        (it->second.order.isBuy() && reservation_price<=0) ||
        (it->second.order.isLimit() && it->second.order.isBuy() && (it->second.order.price!=reservation_price))
        )
        return false;
        reserveExposure(it->second.order, reservation_price);
        it->second.order.status=OrderStatus::ACCEPTED;
        if(it->second.order.isBuy())it->second.reservation_price=reservation_price;
        return true;
    }
    bool OrderManager::rejectOrder(OrderId id)
    {
        auto it=orders.find(id);
        if(it==orders.end() || it->second.order.status!=OrderStatus::NEW)
        return false;
        it->second.order.status=OrderStatus::REJECTED;
        return true;
    }

    bool OrderManager::markResting(OrderId id )
    {
        auto it=orders.find(id);
        if(it==orders.end() ||
        !it->second.order.isLimit())
        return false;

        if(it->second.order.status==OrderStatus::ACCEPTED)
        {it->second.order.status=OrderStatus::RESTING;
            return true;}
        if(it->second.order.status==OrderStatus::PARTIALLY_FILLED)
        return true;
        return false;

    }
    bool OrderManager::cancelOrder(OrderId id)
    {
        auto it=orders.find(id);
        if(it==orders.end() || !it->second.isActive())
        return false;
        releaseExposure(it->second,it->second.order.remaining_quantity);
        it->second.order.status=OrderStatus::CANCELLED;
        return true;

    }
    bool OrderManager::applyTrade(const Trade& trade)
    {
        auto itb=orders.find(trade.buy_order_id);
        auto its=orders.find(trade.sell_order_id);
        if(itb==orders.end() ||
            its==orders.end() ||
            trade.buy_order_id==trade.sell_order_id ||
            !itb->second.order.isBuy() ||
            !its->second.order.isSell() ||
            itb->second.order.trader_id!=trade.buyer_id ||
            its->second.order.trader_id!=trade.seller_id ||
            !itb->second.isActive() ||
            !its->second.isActive() ||
            trade.quantity<=0 ||
            trade.price<=0 ||
            itb->second.order.remaining_quantity<trade.quantity ||
            its->second.order.remaining_quantity<trade.quantity ||
            (itb->second.order.isLimit() && itb->second.order.price<trade.price) ||
            (its->second.order.isLimit() && its->second.order.price>trade.price) ||
            (itb->second.order.isMarket() && itb->second.reservation_price<trade.price)
        )
        return false;
        applyFill(itb->second,trade.price,trade.quantity);
        applyFill(its->second,trade.price,trade.quantity);
        return true;
    }
   bool OrderManager::contains(OrderId id) const
    {
        return orders.find(id)!=orders.end();
    }

    const OrderRecord* OrderManager::getOrder(OrderId id) const
    {
        auto it = orders.find(id);

        if (it == orders.end())
            return nullptr;

        return &it->second;
    }

    std::vector<OrderRecord> OrderManager::getActiveOrders(TraderId id) const
    {
        const auto trader = trader_states.find(id);
        if(trader == trader_states.end())
            return {};

        const auto& ids = trader->second.active_orders;
        std::vector<OrderRecord> result;
        result.reserve(ids.size());
        for(OrderId order_id : ids)
            result.push_back(orders.at(order_id));
        return result;
    }

    TraderExposure OrderManager::getExposure(TraderId id) const
    {
        const auto trader = trader_states.find(id);
        if(trader == trader_states.end())
            return {};

        auto exposure = trader->second.exposure;
        exposure.active_order_count = trader->second.active_orders.size();
        return exposure;
    }

    bool OrderManager::ownsOrder(TraderId trader_id, OrderId order_id) const
    {
        const auto* record = getOrder(order_id);

        return record != nullptr && record->order.trader_id == trader_id;
    }

    bool OrderManager::isActive(OrderId id) const
    {
        const auto* record = getOrder(id);

        return record != nullptr && record->isActive();
    }

    std::size_t OrderManager::orderCount() const
    {
        return orders.size();
    }

    std::size_t OrderManager::activeOrderCount(TraderId id) const
    {
        return getExposure(id).active_order_count;
    }

    void OrderManager::clear()
    {
        orders.clear();
        trader_states.clear();
    }


}   
