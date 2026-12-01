#include "trading_gateway.hpp"

#include <stdexcept>

namespace trading
{
    TradingGateway::TradingGateway(Exchange& exchange, TraderId trader_id)
        : exchange(exchange), trader_id(trader_id)
    {
        if(!exchange.hasTrader(trader_id))
            throw std::invalid_argument("Trading gateway requires a registered trader");
    }

    GatewayExecutionReport TradingGateway::submitLimitOrder(Side side, Price price,
                                                            Quantity quantity,
                                                            Timestamp timestamp)
    {
        return submitOrder(side, OrderType::LIMIT, price, quantity, timestamp);
    }

    GatewayExecutionReport TradingGateway::submitMarketOrder(Side side, Quantity quantity,
                                                             Timestamp timestamp)
    {
        return submitOrder(side, OrderType::MARKET, 0, quantity, timestamp);
    }

    GatewayExecutionReport TradingGateway::submitOrder(Side side, OrderType type, Price price,
                                                       Quantity quantity, Timestamp timestamp)
    {
        const auto report = exchange.submitOrder({trader_id, side, type, price, quantity},
                                                 timestamp);
        GatewayExecutionReport result{
            report.order_id,
            report.accepted,
            report.status,
            report.filled_quantity,
            report.remaining_quantity,
            report.reject_reason,
            report.risk_reject_reason,
            {}
        };
        result.fills.reserve(report.trades.size());
        for(const auto& trade : report.trades)
            result.fills.push_back({trade.price, trade.quantity, trade.timestamp});
        return result;
    }

    CancelResult TradingGateway::cancelOrder(OrderId order_id)
    {
        auto result = exchange.cancelOrder(trader_id, order_id);
        if(result.reject_reason == ExchangeRejectReason::NOT_ORDER_OWNER)
            result.reject_reason = ExchangeRejectReason::ORDER_NOT_FOUND;
        return result;
    }

    std::optional<OrderRecord> TradingGateway::getOrder(OrderId order_id) const
    {
        const auto* record = exchange.getOrder(order_id);
        if(record && record->order.trader_id == trader_id)
            return *record;
        return std::nullopt;
    }

    std::vector<OrderRecord> TradingGateway::getActiveOrders() const
    {
        return exchange.getActiveOrders(trader_id);
    }

    PortfolioSnapshot TradingGateway::getPortfolio() const
    {
        const auto& portfolio = *exchange.getPortfolio(trader_id);
        return {
            portfolio.getInitialCash(),
            portfolio.getCash(),
            portfolio.getPosition(),
            portfolio.getAverageEntryPrice(),
            portfolio.getRealizedPnL()
        };
    }

    TraderExposure TradingGateway::getExposure() const
    {
        return exchange.getExposure(trader_id);
    }

    MarketSnapshot TradingGateway::getMarketSnapshot(Timestamp timestamp, std::size_t depth) const
    {
        return MarketData::snapshot(exchange, timestamp, depth);
    }
}
