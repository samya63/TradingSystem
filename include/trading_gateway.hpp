#pragma once

#include "exchange.hpp"
#include "market_data.hpp"

namespace trading
{
    struct ExecutionFill
    {
        Price price{0};
        Quantity quantity{0};
        Timestamp timestamp{0};
    };

    struct GatewayExecutionReport
    {
        OrderId order_id{0};
        bool accepted{false};
        OrderStatus status{OrderStatus::NEW};
        Quantity filled_quantity{0};
        Quantity remaining_quantity{0};
        ExchangeRejectReason reject_reason{ExchangeRejectReason::NONE};
        RiskRejectReason risk_reject_reason{RiskRejectReason::NONE};
        std::vector<ExecutionFill> fills;
    };

    struct PortfolioSnapshot
    {
        Cash initial_cash{0};
        Cash cash{0};
        Position position{0};
        double average_entry_price{0};
        double realized_pnl{0};
    };

    class TradingGateway
    {
    public:
        // The Exchange must outlive the gateway. The trader must already be registered.
        TradingGateway(Exchange& exchange, TraderId trader_id);

        GatewayExecutionReport submitLimitOrder(Side side, Price price, Quantity quantity,
                                                Timestamp timestamp);
        GatewayExecutionReport submitMarketOrder(Side side, Quantity quantity,
                                                 Timestamp timestamp);
        // Foreign and nonexistent orders both return ORDER_NOT_FOUND.
        CancelResult cancelOrder(OrderId order_id);

        std::optional<OrderRecord> getOrder(OrderId order_id) const;
        // Active orders are returned in unspecified order.
        std::vector<OrderRecord> getActiveOrders() const;
        PortfolioSnapshot getPortfolio() const;
        TraderExposure getExposure() const;
        MarketSnapshot getMarketSnapshot(Timestamp timestamp, std::size_t depth) const;

    private:
        Exchange& exchange;
        const TraderId trader_id;

        GatewayExecutionReport submitOrder(Side side, OrderType type, Price price,
                                           Quantity quantity, Timestamp timestamp);
    };
}
