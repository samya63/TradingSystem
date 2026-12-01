#pragma once
#include "types.hpp"
#include "order_manager.hpp"
#include "portfolio.hpp"
#include "order.hpp"
#include <cstdint>
namespace trading
{
    struct RiskLimits
    {
        Quantity max_order_quantity{100};
        Position max_long_position{1000};
        Position max_short_position{1000};
        Cash max_order_notional{100000};
        double max_price_deviation {0.1};
        bool enforce_cash_limit{true};    
    };
    struct RiskContext
    {
        TraderExposure  exposure{};
        Price reference_price{0};
        Price estimated_execution_price{0};        
    };
    enum class RiskRejectReason:std::uint8_t
    {
        NONE,//no  violation
        INVALID_ORDER,//structurally invalid order
        TRADER_MISMATCH,//order and portfolio owners differ
        ORDER_QUANTITY_LIMIT,
        LONG_POSITION_LIMIT,
        SHORT_POSITION_LIMIT,
        ORDER_NOTIONAL_LIMIT,
        INSUFFICIENT_CASH,
        PRICE_COLLAR_VIOLATION,
        INVALID_REFERENCE_PRICE,//reference price unusable
        INVALID_EXECUTION_PRICE//maket order risk price is unusable

    };
    struct RiskResult
    {
        bool accepted{false};
        RiskRejectReason reason{RiskRejectReason::NONE};
    };
    class RiskManager
    {
        RiskLimits risk_limits{};

        bool isValidOrder(const Order& order) const;
        Price getRiskPrice(const Order& order,const RiskContext& risk_context) const;
        RiskRejectReason checkQuantityLimit(const Order& order) const;
        RiskRejectReason checkPositionLimit(const Order& order, const Portfolio& portfolio,const RiskContext& risk_context) const;
        RiskRejectReason checkNotionalLimit(const Order& order, Price risk_price) const;
        RiskRejectReason checkCashLimit(const Order& order,const Portfolio& portfolio,const RiskContext& risk_context,  Price risk_price) const;
        RiskRejectReason checkPriceCollar(const Order& order,const RiskContext& risk_context) const;


        public:

        RiskManager(const RiskLimits& risk_limits);
        RiskResult checkOrder(const Order& order, const Portfolio& portfolio, const RiskContext& risk_context) const;
        const RiskLimits& getLimits() const;
        void setLimits(const RiskLimits& risk_limits);

    };

}