#include "trading_gateway.hpp"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

namespace py = pybind11;
using namespace trading;

PYBIND11_MODULE(trading_core, module)
{
    module.doc() = "Single-asset exchange and trader-specific gateways";

    py::enum_<Side>(module, "Side")
        .value("BUY", Side::BUY)
        .value("SELL", Side::SELL);

    py::enum_<OrderType>(module, "OrderType")
        .value("MARKET", OrderType::MARKET)
        .value("LIMIT", OrderType::LIMIT);

    py::enum_<OrderStatus>(module, "OrderStatus")
        .value("NEW", OrderStatus::NEW)
        .value("ACCEPTED", OrderStatus::ACCEPTED)
        .value("RESTING", OrderStatus::RESTING)
        .value("PARTIALLY_FILLED", OrderStatus::PARTIALLY_FILLED)
        .value("FILLED", OrderStatus::FILLED)
        .value("CANCELLED", OrderStatus::CANCELLED)
        .value("REJECTED", OrderStatus::REJECTED);

    py::enum_<ExchangeRejectReason>(module, "ExchangeRejectReason")
        .value("NONE", ExchangeRejectReason::NONE)
        .value("UNKNOWN_TRADER", ExchangeRejectReason::UNKNOWN_TRADER)
        .value("RISK_REJECTED", ExchangeRejectReason::RISK_REJECTED)
        .value("ORDER_NOT_FOUND", ExchangeRejectReason::ORDER_NOT_FOUND)
        .value("NOT_ORDER_OWNER", ExchangeRejectReason::NOT_ORDER_OWNER)
        .value("ORDER_NOT_ACTIVE", ExchangeRejectReason::ORDER_NOT_ACTIVE)
        .value("INTERNAL_ERROR", ExchangeRejectReason::INTERNAL_ERROR);

    py::enum_<RiskRejectReason>(module, "RiskRejectReason")
        .value("NONE", RiskRejectReason::NONE)
        .value("INVALID_ORDER", RiskRejectReason::INVALID_ORDER)
        .value("TRADER_MISMATCH", RiskRejectReason::TRADER_MISMATCH)
        .value("ORDER_QUANTITY_LIMIT", RiskRejectReason::ORDER_QUANTITY_LIMIT)
        .value("LONG_POSITION_LIMIT", RiskRejectReason::LONG_POSITION_LIMIT)
        .value("SHORT_POSITION_LIMIT", RiskRejectReason::SHORT_POSITION_LIMIT)
        .value("ORDER_NOTIONAL_LIMIT", RiskRejectReason::ORDER_NOTIONAL_LIMIT)
        .value("INSUFFICIENT_CASH", RiskRejectReason::INSUFFICIENT_CASH)
        .value("PRICE_COLLAR_VIOLATION", RiskRejectReason::PRICE_COLLAR_VIOLATION)
        .value("INVALID_REFERENCE_PRICE", RiskRejectReason::INVALID_REFERENCE_PRICE)
        .value("INVALID_EXECUTION_PRICE", RiskRejectReason::INVALID_EXECUTION_PRICE);

    py::class_<RiskLimits>(module, "RiskLimits")
        .def(py::init<>())
        .def_readwrite("max_order_quantity", &RiskLimits::max_order_quantity)
        .def_readwrite("max_long_position", &RiskLimits::max_long_position)
        .def_readwrite("max_short_position", &RiskLimits::max_short_position)
        .def_readwrite("max_order_notional", &RiskLimits::max_order_notional)
        .def_readwrite("max_price_deviation", &RiskLimits::max_price_deviation)
        .def_readwrite("enforce_cash_limit", &RiskLimits::enforce_cash_limit);

    py::class_<ExecutionFill>(module, "ExecutionFill")
        .def_readonly("price", &ExecutionFill::price)
        .def_readonly("quantity", &ExecutionFill::quantity)
        .def_readonly("timestamp", &ExecutionFill::timestamp);

    py::class_<GatewayExecutionReport>(module, "ExecutionReport")
        .def_readonly("order_id", &GatewayExecutionReport::order_id)
        .def_readonly("accepted", &GatewayExecutionReport::accepted)
        .def_readonly("status", &GatewayExecutionReport::status)
        .def_readonly("filled_quantity", &GatewayExecutionReport::filled_quantity)
        .def_readonly("remaining_quantity", &GatewayExecutionReport::remaining_quantity)
        .def_readonly("reject_reason", &GatewayExecutionReport::reject_reason)
        .def_readonly("risk_reject_reason", &GatewayExecutionReport::risk_reject_reason)
        .def_property_readonly("fills", [](const GatewayExecutionReport& report) {
            return report.fills;
        });

    py::class_<CancelResult>(module, "CancelResult")
        .def_readonly("order_id", &CancelResult::order_id)
        .def_readonly("trader_id", &CancelResult::trader_id)
        .def_readonly("success", &CancelResult::success)
        .def_readonly("cancelled_quantity", &CancelResult::cancelled_quantity)
        .def_readonly("reject_reason", &CancelResult::reject_reason);

    py::class_<Order>(module, "Order")
        .def_readonly("id", &Order::id)
        .def_readonly("trader_id", &Order::trader_id)
        .def_readonly("price", &Order::price)
        .def_readonly("quantity", &Order::quantity)
        .def_readonly("remaining_quantity", &Order::remaining_quantity)
        .def_readonly("timestamp", &Order::timestamp)
        .def_readonly("sequence", &Order::sequence)
        .def_readonly("side", &Order::side)
        .def_readonly("status", &Order::status)
        .def_readonly("type", &Order::type)
        .def_property_readonly("filled_quantity", &Order::filledQuantity);

    py::class_<OrderRecord>(module, "OrderSnapshot")
        .def_property_readonly("order", [](const OrderRecord& record) { return record.order; })
        .def_readonly("executed_notional", &OrderRecord::executed_notional)
        .def_readonly("reservation_price", &OrderRecord::reservation_price)
        .def_property_readonly("is_active", &OrderRecord::isActive)
        .def_property_readonly("is_terminal", &OrderRecord::isTerminal)
        .def_property_readonly("average_execution_price", &OrderRecord::getAverageExecutionPrice)
        .def_property_readonly("reserved_cash", &OrderRecord::getReservedCash);

    py::class_<PortfolioSnapshot>(module, "PortfolioSnapshot")
        .def_readonly("initial_cash", &PortfolioSnapshot::initial_cash)
        .def_readonly("cash", &PortfolioSnapshot::cash)
        .def_readonly("position", &PortfolioSnapshot::position)
        .def_readonly("average_entry_price", &PortfolioSnapshot::average_entry_price)
        .def_readonly("realized_pnl", &PortfolioSnapshot::realized_pnl);

    py::class_<TraderExposure>(module, "ExposureSnapshot")
        .def_readonly("outstanding_buy_quantity", &TraderExposure::outstanding_buy_quantity)
        .def_readonly("outstanding_sell_quantity", &TraderExposure::outstanding_sell_quantity)
        .def_readonly("reserved_cash", &TraderExposure::reserved_cash)
        .def_readonly("active_order_count", &TraderExposure::active_order_count);

    py::class_<PriceLevel>(module, "PriceLevel")
        .def_readonly("price", &PriceLevel::price)
        .def_readonly("quantity", &PriceLevel::quantity);

    py::class_<MarketSnapshot>(module, "MarketSnapshot")
        .def_readonly("best_bid", &MarketSnapshot::best_bid)
        .def_readonly("best_ask", &MarketSnapshot::best_ask)
        .def_readonly("spread", &MarketSnapshot::spread)
        .def_readonly("mid_price", &MarketSnapshot::mid_price)
        .def_readonly("imbalance", &MarketSnapshot::imbalance)
        .def_readonly("last_trade_price", &MarketSnapshot::last_trade_price)
        .def_readonly("timestamp", &MarketSnapshot::timestamp)
        .def_property_readonly("bids", [](const MarketSnapshot& snapshot) { return snapshot.bids; })
        .def_property_readonly("asks", [](const MarketSnapshot& snapshot) { return snapshot.asks; });

    py::class_<TradingGateway>(module, "TradingGateway")
        .def("submit_limit_order", &TradingGateway::submitLimitOrder,
             py::arg("side"), py::arg("price"), py::arg("quantity"), py::arg("timestamp"))
        .def("submit_market_order", &TradingGateway::submitMarketOrder,
             py::arg("side"), py::arg("quantity"), py::arg("timestamp"))
        .def("cancel_order", &TradingGateway::cancelOrder, py::arg("order_id"))
        .def("get_order", &TradingGateway::getOrder, py::arg("order_id"))
        .def("get_active_orders", &TradingGateway::getActiveOrders)
        .def("get_portfolio", &TradingGateway::getPortfolio)
        .def("get_exposure", &TradingGateway::getExposure)
        .def("get_market_snapshot", &TradingGateway::getMarketSnapshot,
             py::arg("timestamp"), py::arg("depth"));

    py::class_<Trade>(module, "RecordedTrade")
        .def_readonly("id", &Trade::id)
        .def_readonly("buy_order_id", &Trade::buy_order_id)
        .def_readonly("sell_order_id", &Trade::sell_order_id)
        .def_readonly("buyer_id", &Trade::buyer_id)
        .def_readonly("seller_id", &Trade::seller_id)
        .def_readonly("price", &Trade::price)
        .def_readonly("quantity", &Trade::quantity)
        .def_readonly("timestamp", &Trade::timestamp)
        .def_readonly("sequence", &Trade::sequence)
        .def_readonly("aggressor_side", &Trade::aggressor_side);

    py::class_<RecordedRequest>(module, "RecordedRequest")
        .def_readonly("trader_id", &RecordedRequest::trader_id)
        .def_readonly("order_id", &RecordedRequest::order_id)
        .def_readonly("timestamp", &RecordedRequest::timestamp)
        .def_readonly("success", &RecordedRequest::success)
        .def_readonly("status", &RecordedRequest::status)
        .def_readonly("filled_quantity", &RecordedRequest::filled_quantity)
        .def_readonly("remaining_quantity", &RecordedRequest::remaining_quantity)
        .def_readonly("cancelled_quantity", &RecordedRequest::cancelled_quantity)
        .def_readonly("reject_reason", &RecordedRequest::reject_reason)
        .def_readonly("risk_reject_reason", &RecordedRequest::risk_reject_reason)
        .def_readonly("best_bid_before", &RecordedRequest::best_bid_before)
        .def_readonly("best_ask_before", &RecordedRequest::best_ask_before)
        .def_readonly("trades", &RecordedRequest::trades)
        .def_property_readonly("side", [](const RecordedRequest& row) -> std::optional<Side> {
            if(row.submission) return row.submission->side;
            return std::nullopt;
        })
        .def_property_readonly("order_type", [](const RecordedRequest& row) -> std::optional<OrderType> {
            if(row.submission) return row.submission->type;
            return std::nullopt;
        })
        .def_property_readonly("requested_price", [](const RecordedRequest& row) -> std::optional<Price> {
            if(row.submission && row.submission->type == OrderType::LIMIT) return row.submission->price;
            return std::nullopt;
        })
        .def_property_readonly("requested_quantity", [](const RecordedRequest& row) -> std::optional<Quantity> {
            if(row.submission) return row.submission->quantity;
            return std::nullopt;
        });

    py::class_<Exchange>(module, "Exchange")
        .def(py::init<const RiskLimits&, Price>(),
             py::arg("risk_limits"), py::arg("initial_reference_price"))
        .def("register_trader", &Exchange::registerTrader, py::arg("trader_id"), py::arg("initial_cash"))
        .def("set_request_recording", &Exchange::setRequestRecording, py::arg("enabled"))
        .def("drain_recorded_requests", &Exchange::drainRecordedRequests)
        .def("has_trader", &Exchange::hasTrader, py::arg("trader_id"))
        .def("trader_count", &Exchange::traderCount)
        .def("get_risk_limits", [](const Exchange& exchange) { return exchange.getRiskLimits(); })
        .def("set_risk_limits", &Exchange::setRiskLimits, py::arg("risk_limits"))
        .def("create_gateway",
             [](Exchange& exchange, TraderId trader_id) { return TradingGateway(exchange, trader_id); },
             py::arg("trader_id"), py::keep_alive<0, 1>());
}
