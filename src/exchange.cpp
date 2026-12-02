#include "exchange.hpp"
#include <stdexcept>
#include <utility>

namespace trading
{
    // ========================================================
    // Constructor
    // ========================================================

    Exchange::Exchange(const RiskLimits& limits,
                       Price initial_reference_price)
        : risk_manager{limits},
          initial_reference_price{initial_reference_price}
    {
        if(initial_reference_price <= 0)
            throw std::invalid_argument("Invalid initial reference price");
    }

    // ========================================================
    // Trader management
    // ========================================================

    bool Exchange::registerTrader(TraderId trader_id, Cash initial_cash)
    {
        if(initial_cash < 0)
            return false;

        return portfolios.try_emplace(
            trader_id, trader_id, initial_cash
        ).second;
    }

    bool Exchange::hasTrader(TraderId trader_id) const
    {
        return portfolios.find(trader_id)!=portfolios.end();
    }

    std::size_t Exchange::traderCount() const
    {
        return portfolios.size();
    }

    // ========================================================
    // Trader information
    // ========================================================

    const Portfolio* Exchange::getPortfolio(TraderId trader_id) const
    {
        auto it = portfolios.find(trader_id);

        if(it == portfolios.end())
            return nullptr;

        return &it->second;
    }

    const OrderRecord* Exchange::getOrder(OrderId order_id) const
    {
        return order_manager.getOrder(order_id);
    }

    std::vector<OrderRecord> Exchange::getActiveOrders(TraderId trader_id) const
    {
        return order_manager.getActiveOrders(trader_id);
    }

    TraderExposure Exchange::getExposure(TraderId trader_id) const
    {
        return order_manager.getExposure(trader_id);
    }

    // ========================================================
    // Market information
    // ========================================================

    const OrderBook& Exchange::getOrderBook() const
    {
        return matching_engine.getOrderBook();
    }

    std::optional<Price> Exchange::getLastTradePrice() const
    {
        return last_trade_price;
    }

    Price Exchange::getReferencePrice() const
    {
        return last_trade_price.value_or(initial_reference_price);
    }

    // ========================================================
    // Risk configuration
    // ========================================================

    const RiskLimits& Exchange::getRiskLimits() const
    {
        return risk_manager.getLimits();
    }

    void Exchange::setRiskLimits(const RiskLimits& limits)
    {
        risk_manager.setLimits(limits);
    }

    Order Exchange::createOrder(const OrderRequest& order_request,Timestamp ts)
    {
        return {
            next_order_id++,
            order_request.trader_id,
            order_request.price,
            order_request.quantity,
            order_request.quantity,
            ts,next_sequence++,
            order_request.side,
            OrderStatus::NEW,
            order_request.type
        };
    }

    Price Exchange::estimateExecutionPrice(const Order& order) const
    {
        if(order.isLimit())
        return order.price;
        std::optional<Price> p;
        if(order.isBuy())
        p=getOrderBook().estimateMarketBuyPrice(order.quantity);
        if(order.isSell())
        p=getOrderBook().bestBid();
        if(p)
        return *p;
        else
        return getReferencePrice();


    }
    RiskContext Exchange::buildRiskContext(const Order& order) const
    {
        return{order_manager.getExposure(order.trader_id),getReferencePrice(),estimateExecutionPrice(order)};

    }
    void Exchange::processTrade(const Trade& trade)
    {
        auto itb=portfolios.find(trade.buyer_id);
        auto its=portfolios.find(trade.seller_id);
        if(itb==portfolios.end() || its==portfolios.end())
        throw std::logic_error{"trader not found in portfolios"};

        if(!order_manager.applyTrade(trade))
        throw std::logic_error{"OMS not updated"};

        if(!itb->second.applyTrade(trade))
        throw std::logic_error{"Buyer portfolio not updated"};
        if(trade.buyer_id!=trade.seller_id && !its->second.applyTrade(trade))
        throw std::logic_error("Seller portfolio not updated");

        last_trade_price=trade.price;
    }

    void Exchange::finalizeOrder(const MatchResult& result)
    {
    const auto* record = order_manager.getOrder(result.order_id);

    if(!record)
        throw std::logic_error("Order not found in OMS");

    if(record->order.filledQuantity() != result.filled_quantity ||
       record->order.remaining_quantity != result.remaining_quantity)
        throw std::logic_error("Order quantity mismatch");

    switch(result.status)
    {
        case OrderStatus::RESTING:
        case OrderStatus::PARTIALLY_FILLED:
        {
            if(!order_manager.markResting(result.order_id))
                throw std::logic_error("Failed to mark order as resting");

            break;
        }

        case OrderStatus::FILLED:
        {
            if(record->order.status != OrderStatus::FILLED)
                throw std::logic_error("Filled order status mismatch");

            break;
        }

        case OrderStatus::CANCELLED:
        {
            if(!order_manager.cancelOrder(result.order_id))
                throw std::logic_error("Failed to cancel order in OMS");

            break;
        }

        default:
            throw std::logic_error("Unexpected matching result status");
    }

    if(record->order.status != result.status)
        throw std::logic_error("Final order status mismatch");
    }

    void Exchange::setRequestRecording(bool enabled)
    {
        recording_enabled = enabled;
        if(!enabled)
            recorded_requests.clear();
    }

    std::vector<RecordedRequest> Exchange::drainRecordedRequests()
    {
        return std::exchange(recorded_requests, {});
    }

    ExecutionReport Exchange::submitOrder(const OrderRequest& request, Timestamp timestamp)
    {
        if(!recording_enabled)
            return executeOrder(request, timestamp);

        recorded_requests.push_back({
            request.trader_id, 0, request, timestamp, {}, {}, {}, {}, {},
            ExchangeRejectReason::NONE, RiskRejectReason::NONE,
            getOrderBook().bestBid(), getOrderBook().bestAsk(), {}
        });
        auto& record = recorded_requests.back();
        auto report = executeOrder(request, timestamp);
        record.order_id = report.order_id;
        record.success = report.accepted;
        record.status = report.status;
        record.filled_quantity = report.filled_quantity;
        record.remaining_quantity = report.remaining_quantity;
        if(report.status == OrderStatus::CANCELLED)
            record.cancelled_quantity = request.quantity - report.filled_quantity;
        record.reject_reason = report.reject_reason;
        record.risk_reject_reason = report.risk_reject_reason;
        return report;
    }

    CancelResult Exchange::cancelOrder(TraderId trader_id, OrderId order_id)
    {
        if(!recording_enabled)
            return executeCancellation(trader_id, order_id);

        recorded_requests.push_back({
            trader_id, order_id, {}, {}, {}, {}, {}, {}, {},
            ExchangeRejectReason::NONE, RiskRejectReason::NONE, {}, {}, {}
        });
        auto& record = recorded_requests.back();
        auto result = executeCancellation(trader_id, order_id);
        record.success = result.success;
        record.cancelled_quantity = result.cancelled_quantity;
        record.reject_reason = result.reject_reason;
        const auto* order = getOrder(order_id);
        if(order && order->order.trader_id == trader_id)
        {
            record.status = order->order.status;
            record.filled_quantity = order->order.filledQuantity();
            record.remaining_quantity = order->order.remaining_quantity;
        }
        return result;
    }

    ExecutionReport Exchange::executeOrder(const OrderRequest& request,
                                      Timestamp timestamp)
{
    ExecutionReport report{};
    report.trader_id = request.trader_id;

    // 1. Validate trader
    auto it = portfolios.find(request.trader_id);

    if(it == portfolios.end())
    {
        report.status = OrderStatus::REJECTED;
        report.reject_reason = ExchangeRejectReason::UNKNOWN_TRADER;
        return report;
    }

    // 2. Create and register order
    Order order = createOrder(request, timestamp);

    report.order_id = order.id;
    if(recording_enabled)
        recorded_requests.back().order_id = order.id;
    report.remaining_quantity = order.quantity;

    if(!order_manager.registerOrder(order))
        throw std::logic_error("Failed to register order");

    // 3. Risk verification
    RiskContext context = buildRiskContext(order);

    RiskResult risk_result = risk_manager.checkOrder(
        order, it->second, context
    );

    if(!risk_result.accepted)
    {
        if(!order_manager.rejectOrder(order.id))
            throw std::logic_error("Failed to reject order in OMS");

        report.status = OrderStatus::REJECTED;
        report.reject_reason = ExchangeRejectReason::RISK_REJECTED;
        report.risk_reject_reason = risk_result.reason;

        return report;
    }

    // 4. Accept order and reserve exposure
    Price reservation_price{0};

    if(order.isBuy())
    {
        reservation_price = order.isLimit()
            ? order.price
            : context.estimated_execution_price;
    }

    if(!order_manager.acceptOrder(order.id, reservation_price))
        throw std::logic_error("Failed to accept order in OMS");

    // 5. Matching
    MatchResult result = matching_engine.processOrder(order);

    if(result.status == OrderStatus::REJECTED)
        throw std::logic_error("Matching engine rejected accepted order");

    // 6. Process all executions
    for(const auto& trade : result.trades)
    {
        processTrade(trade);
        if(recording_enabled)
            recorded_requests.back().trades.push_back(trade);
    }

    // 7. Synchronize final order status
    finalizeOrder(result);

    // 8. Construct execution report
    report.accepted = true;
    report.status = result.status;
    report.filled_quantity = result.filled_quantity;
    report.remaining_quantity = result.remaining_quantity;
    report.trades = std::move(result.trades);

    return report;
}

CancelResult Exchange::executeCancellation(TraderId trader_id,
                                   OrderId order_id)
{
    CancelResult result{};

    result.trader_id = trader_id;
    result.order_id = order_id;

    // 1. Validate trader
    if(!hasTrader(trader_id))
    {
        result.reject_reason = ExchangeRejectReason::UNKNOWN_TRADER;
        return result;
    }

    // 2. Verify order exists
    const auto* record = order_manager.getOrder(order_id);

    if(!record)
    {
        result.reject_reason = ExchangeRejectReason::ORDER_NOT_FOUND;
        return result;
    }

    // 3. Verify ownership
    if(record->order.trader_id != trader_id)
    {
        result.reject_reason = ExchangeRejectReason::NOT_ORDER_OWNER;
        return result;
    }

    // 4. Verify order is active
    if(!record->isActive())
    {
        result.reject_reason = ExchangeRejectReason::ORDER_NOT_ACTIVE;
        return result;
    }

    // 5. Save remaining quantity
    Quantity cancelled_quantity = record->order.remaining_quantity;

    // 6. Remove from order book
    if(!matching_engine.cancelOrder(order_id))
        throw std::logic_error("Failed to cancel order in matching engine");

    // 7. Release reservations and update OMS
    if(!order_manager.cancelOrder(order_id))
        throw std::logic_error("Failed to cancel order in OMS");

    // 8. Return cancellation result
    result.success = true;
    result.cancelled_quantity = cancelled_quantity;

    return result;
}












}
