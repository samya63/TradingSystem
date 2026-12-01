#include "risk_manager.hpp"
#include <cmath>
#include <stdexcept>
namespace trading
{
    RiskManager::RiskManager(const RiskLimits& risk_limits):risk_limits{risk_limits}
    {
        if(risk_limits.max_long_position<0 ||
            risk_limits.max_order_quantity<=0 ||
            risk_limits.max_short_position<0 ||
            risk_limits.max_order_notional<=0 ||
            risk_limits.max_price_deviation<0 ||
            !std::isfinite(risk_limits.max_price_deviation)
        
        )
        throw std::invalid_argument("Invalid risk limits");
    }

    const RiskLimits& RiskManager:: getLimits() const
    {
        return risk_limits;
    }

    void RiskManager::setLimits(const RiskLimits& risk_limits)
    {
        if(risk_limits.max_long_position<0 ||
            risk_limits.max_order_quantity<=0 ||
            risk_limits.max_short_position<0 ||
            risk_limits.max_order_notional<=0 ||
            risk_limits.max_price_deviation<0 ||
            !std::isfinite(risk_limits.max_price_deviation)
        
        )
        throw std::invalid_argument("Invalid risk limits");

        
        this->risk_limits=risk_limits;
    }

    bool RiskManager::isValidOrder(const Order& order) const
    {
        return !(!(order.status==OrderStatus::NEW) || !(order.quantity>0) || !(order.remaining_quantity==order.quantity) || !(order.isBuy() || order.isSell()) ||!(order.type==OrderType::LIMIT || order.type==OrderType::MARKET) || (order.type==OrderType::LIMIT && order.price<=0) );
    }

    Price RiskManager::getRiskPrice(const Order& order,const RiskContext& risk_context) const
    {
        if(order.type==OrderType::LIMIT)
        return order.price;
        else
        return risk_context.estimated_execution_price;//conservative upper execution bound
    }
    RiskRejectReason RiskManager::checkQuantityLimit(const Order& order) const
    {
        if(order.quantity>risk_limits.max_order_quantity)
        return RiskRejectReason::ORDER_QUANTITY_LIMIT;
        else
        return RiskRejectReason::NONE;
    }
    RiskRejectReason RiskManager::checkPositionLimit(const Order& order, const Portfolio& portfolio,const RiskContext& risk_context) const
    {
        if(order.isBuy())
        {
            if(static_cast<__int128>(portfolio.getPosition())+static_cast<__int128>(risk_context.exposure.outstanding_buy_quantity)+static_cast<__int128>(order.quantity)>risk_limits.max_long_position)
            return RiskRejectReason::LONG_POSITION_LIMIT;
            
            
        }
        else
        {
            if(-static_cast<__int128>(portfolio.getPosition())+static_cast<__int128>(risk_context.exposure.outstanding_sell_quantity)+static_cast<__int128>(order.quantity)>risk_limits.max_short_position)
            return RiskRejectReason::SHORT_POSITION_LIMIT;
        }
        return RiskRejectReason::NONE;

    }
    RiskRejectReason RiskManager::checkNotionalLimit(const Order& order, Price risk_price) const
    {
        if(order.quantity<=risk_limits.max_order_notional/risk_price)
        return RiskRejectReason::NONE;
        return RiskRejectReason::ORDER_NOTIONAL_LIMIT;
    }
    RiskRejectReason RiskManager:: checkCashLimit(const Order& order,const Portfolio& portfolio,const RiskContext& risk_context,  Price risk_price) const
    {
        if(!risk_limits.enforce_cash_limit || order.isSell())
        return RiskRejectReason::NONE;
        if(portfolio.getCash()<risk_context.exposure.reserved_cash)
        return RiskRejectReason::INSUFFICIENT_CASH;
        Cash av=portfolio.getCash()-risk_context.exposure.reserved_cash;
        if(av/risk_price<order.quantity)
        return RiskRejectReason::INSUFFICIENT_CASH;
        return RiskRejectReason::NONE;        

    }
    RiskRejectReason RiskManager:: checkPriceCollar(const Order& order,const RiskContext& risk_context) const
    {
        if(order.isMarket())
        return RiskRejectReason::NONE;
        if(risk_context.reference_price<=0)
        return RiskRejectReason::INVALID_REFERENCE_PRICE;
        double rel_dev=std::abs((double)(order.price-risk_context.reference_price)/(risk_context.reference_price));
        if(rel_dev>risk_limits.max_price_deviation )
        return RiskRejectReason::PRICE_COLLAR_VIOLATION;
        return RiskRejectReason::NONE;

    }
    RiskResult RiskManager:: checkOrder(const Order& order, const Portfolio& portfolio, const RiskContext& risk_context) const
    {
        using Reason = RiskRejectReason;

        if (!isValidOrder(order))
        return {false, Reason::INVALID_ORDER};

        if (order.trader_id != portfolio.getTraderId())
        return {false, Reason::TRADER_MISMATCH};

        Price risk_price = getRiskPrice(order, risk_context);

        if (risk_price <= 0)
        return {false, Reason::INVALID_EXECUTION_PRICE};

        Reason reason;

        reason = checkQuantityLimit(order);
        if (reason != Reason::NONE)
        return {false, reason};

        reason = checkPositionLimit(order, portfolio, risk_context);
        if (reason != Reason::NONE)
        return {false, reason};

        reason = checkNotionalLimit(order, risk_price);
        if (reason != Reason::NONE)
        return {false, reason};

        reason = checkCashLimit(order, portfolio, risk_context, risk_price);
        if (reason != Reason::NONE)
        return {false, reason};

        reason = checkPriceCollar(order, risk_context);
        if (reason != Reason::NONE)
        return {false, reason};

        return {true, Reason::NONE};
    }






}