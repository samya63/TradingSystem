#pragma once
#include "types.hpp"
#include "order.hpp"
#include "trade.hpp"
#include "matching_engine.hpp"
#include "portfolio.hpp"
#include "order_manager.hpp"
#include "risk_manager.hpp"

#include <unordered_map>
#include <vector>
#include <optional>
#include <cstddef>
#include <cstdint>

namespace trading
{
    struct OrderRequest//submitted by the trader
    {
        TraderId trader_id{0};
        Side side{Side::BUY};
        OrderType type{OrderType::LIMIT};
        Price price{0};
        Quantity quantity{0};
    };
    enum class ExchangeRejectReason:std::uint8_t
    {

        NONE,
        UNKNOWN_TRADER,
        RISK_REJECTED,
        ORDER_NOT_FOUND,
        NOT_ORDER_OWNER,
        ORDER_NOT_ACTIVE,
        INTERNAL_ERROR
    };
    struct ExecutionReport//exchanges response to order submsiion
    {
        OrderId order_id{0};
        TraderId trader_id{0};
        bool accepted{false};
        OrderStatus status{OrderStatus::NEW};
        Quantity filled_quantity{0};
        Quantity remaining_quantity{0};
        ExchangeRejectReason reject_reason{ExchangeRejectReason::NONE};
        RiskRejectReason risk_reject_reason{RiskRejectReason::NONE};
        std::vector<Trade> trades{};
    };
    struct CancelResult
    {
        OrderId order_id{0};
        TraderId trader_id{0};
        bool success{false};
        Quantity cancelled_quantity{0};
        ExchangeRejectReason reject_reason{ExchangeRejectReason::NONE};
    };
    // Trusted request journal. A missing submission denotes a cancellation.
    struct RecordedRequest
    {
        TraderId trader_id;
        OrderId order_id;
        std::optional<OrderRequest> submission;
        std::optional<Timestamp> timestamp;
        std::optional<bool> success;
        std::optional<OrderStatus> status;
        std::optional<Quantity> filled_quantity;
        std::optional<Quantity> remaining_quantity;
        std::optional<Quantity> cancelled_quantity;
        ExchangeRejectReason reject_reason;
        RiskRejectReason risk_reject_reason;
        std::optional<Price> best_bid_before;
        std::optional<Price> best_ask_before;
        std::vector<Trade> trades;
    };

    class Exchange
    {
        MatchingEngine matching_engine{};
        OrderManager order_manager{};
        RiskManager risk_manager;
        std::unordered_map<TraderId,Portfolio> portfolios{};
        OrderId next_order_id{1};
        SequenceNumber next_sequence{1};
        std::optional<Price> last_trade_price;
        Price initial_reference_price;
        bool recording_enabled{false};
        std::vector<RecordedRequest> recorded_requests;

        ExecutionReport executeOrder(const OrderRequest&, Timestamp);
        CancelResult executeCancellation(TraderId, OrderId);

        Order createOrder(const OrderRequest&,Timestamp);//generate exchange controlled metadata and construct the internal Order
        RiskContext buildRiskContext(const Order&) const;//retrieve outstanding exposure, reference price and market execution bound
        Price estimateExecutionPrice(const Order&) const;//determine conservative execution price for market orders
        void processTrade(const Trade&);//update OMS,buyer portfolio,seller portfolio, last traded price
        void finalizeOrder(const MatchResult&);//syncs the OMS with the final result returned by MatchingEngine



        public:

        Exchange(const RiskLimits&, Price initial_reference_price);
        bool registerTrader(TraderId,Cash initial_cash);
        bool hasTrader(TraderId) const;
        std::size_t traderCount() const;

        //trading operations
        ExecutionReport submitOrder(const OrderRequest&, Timestamp);
        CancelResult cancelOrder(TraderId, OrderId);

        // Trusted instrumentation, never exposed through TradingGateway.
        void setRequestRecording(bool enabled);
        std::vector<RecordedRequest> drainRecordedRequests();

        //trader information
        const Portfolio* getPortfolio(TraderId) const;
        const OrderRecord* getOrder(OrderId) const;
        std::vector<OrderRecord> getActiveOrders(TraderId) const;
        TraderExposure getExposure(TraderId) const;

        //mkt information
        const OrderBook& getOrderBook() const;
        std::optional<Price> getLastTradePrice() const;
        Price getReferencePrice() const;

        //risk configuration
        const RiskLimits& getRiskLimits() const;
        void setRiskLimits(const RiskLimits&);


    };


}


