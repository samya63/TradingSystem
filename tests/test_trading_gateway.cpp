#include "trading_gateway.hpp"

#include <cassert>
#include <iostream>
#include <stdexcept>
#include <type_traits>

using namespace trading;

namespace
{
    template<typename Gateway>
    concept ExposesAdministrativeAccess = requires(Gateway& gateway) {
        gateway.getExchange();
    } || requires(Gateway& gateway) {
        gateway.registerTrader(TraderId{}, Cash{});
    } || requires(Gateway& gateway) {
        gateway.setRiskLimits(RiskLimits{});
    } || requires(Gateway& gateway) {
        gateway.getPortfolio(TraderId{});
    } || requires(Gateway& gateway) {
        gateway.getExposure(TraderId{});
    } || requires(Gateway& gateway) {
        gateway.getActiveOrders(TraderId{});
    } || requires(Gateway& gateway) {
        gateway.submitOrder(OrderRequest{}, Timestamp{});
    };

    static_assert(!ExposesAdministrativeAccess<TradingGateway>);
    static_assert(!std::is_copy_assignable_v<TradingGateway>);

    void registerTrader(Exchange& exchange, TraderId trader, Cash cash = 10000)
    {
        const bool registered = exchange.registerTrader(trader, cash);
        assert(registered);
    }

    void testBindingAndSubmission()
    {
        Exchange exchange(RiskLimits{}, 100);
        bool rejected = false;
        try
        {
            TradingGateway unknown(exchange, 1);
        }
        catch(const std::invalid_argument&)
        {
            rejected = true;
        }
        assert(rejected);
        assert(exchange.traderCount() == 0);

        registerTrader(exchange, 1);
        TradingGateway gateway(exchange, 1);
        const auto bid = gateway.submitLimitOrder(Side::BUY, 99, 6, 11);
        assert(bid.accepted && bid.status == OrderStatus::RESTING);
        assert(bid.filled_quantity == 0 && bid.remaining_quantity == 6);
        assert(bid.fills.empty());
        const auto record = gateway.getOrder(bid.order_id);
        assert(record && record->order.trader_id == 1);
        assert(record->order.type == OrderType::LIMIT);
        assert(record->order.price == 99 && record->order.timestamp == 11);

        const auto rejected_order = gateway.submitLimitOrder(Side::BUY, 99, 0, 12);
        assert(!rejected_order.accepted && rejected_order.status == OrderStatus::REJECTED);
        assert(rejected_order.reject_reason == ExchangeRejectReason::RISK_REJECTED);
        assert(rejected_order.risk_reject_reason == RiskRejectReason::INVALID_ORDER);
        assert(rejected_order.fills.empty());
        const auto rejected_record = gateway.getOrder(rejected_order.order_id);
        assert(rejected_record && rejected_record->order.status == OrderStatus::REJECTED);

        const auto no_liquidity = gateway.submitMarketOrder(Side::BUY, 2, 13);
        assert(no_liquidity.accepted && no_liquidity.status == OrderStatus::CANCELLED);
        assert(no_liquidity.filled_quantity == 0 && no_liquidity.remaining_quantity == 2);
        assert(no_liquidity.fills.empty());
        const auto market_record = gateway.getOrder(no_liquidity.order_id);
        assert(market_record && market_record->order.type == OrderType::MARKET);
        const auto active = gateway.getActiveOrders();
        assert(active.size() == 1 && active.front().order.id == bid.order_id);
    }

    void testOrderAuthorization()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        TradingGateway buyer(exchange, 1);
        TradingGateway seller(exchange, 2);

        const auto bid = buyer.submitLimitOrder(Side::BUY, 99, 5, 1);
        const auto ask = seller.submitLimitOrder(Side::SELL, 101, 8, 2);
        const auto buyer_active = buyer.getActiveOrders();
        const auto seller_active = seller.getActiveOrders();
        assert(buyer_active.size() == 1 && buyer_active.front().order.id == bid.order_id);
        assert(seller_active.size() == 1 && seller_active.front().order.id == ask.order_id);
        assert(!buyer.getOrder(ask.order_id));
        assert(!seller.getOrder(bid.order_id));
        assert(!seller.getOrder(9999));

        const auto foreign = seller.cancelOrder(bid.order_id);
        const auto missing = seller.cancelOrder(9999);
        assert(!foreign.success && !missing.success);
        assert(foreign.cancelled_quantity == 0 && missing.cancelled_quantity == 0);
        assert(foreign.reject_reason == missing.reject_reason);
        assert(foreign.reject_reason == ExchangeRejectReason::ORDER_NOT_FOUND);
        assert(exchange.getOrderBook().bestBid() == 99);
        assert(buyer.getExposure().reserved_cash == 495);

        const auto cancel = buyer.cancelOrder(bid.order_id);
        assert(cancel.success && cancel.cancelled_quantity == 5);
        assert(buyer.getActiveOrders().empty() && buyer.getExposure().reserved_cash == 0);
        const auto historical = buyer.getOrder(bid.order_id);
        assert(historical && historical->order.status == OrderStatus::CANCELLED);
        assert(historical->order.filledQuantity() == 0);
        assert(!seller.getOrder(bid.order_id));
        assert(seller.cancelOrder(bid.order_id).reject_reason == missing.reject_reason);
        assert(buyer.cancelOrder(bid.order_id).reject_reason == ExchangeRejectReason::ORDER_NOT_ACTIVE);
    }

    void testPrivateExecutionReport()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        registerTrader(exchange, 3);
        TradingGateway first_seller(exchange, 1);
        TradingGateway second_seller(exchange, 2);
        TradingGateway buyer(exchange, 3);

        const auto first_ask = first_seller.submitLimitOrder(Side::SELL, 101, 4, 1);
        const auto second_ask = second_seller.submitLimitOrder(Side::SELL, 102, 6, 2);
        const auto execution = buyer.submitMarketOrder(Side::BUY, 12, 7);
        assert(execution.accepted && execution.status == OrderStatus::CANCELLED);
        assert(execution.filled_quantity == 10 && execution.remaining_quantity == 2);
        assert(execution.fills.size() == 2);
        const auto& [first_price, first_quantity, first_timestamp] = execution.fills[0];
        const auto& [second_price, second_quantity, second_timestamp] = execution.fills[1];
        assert(first_price == 101 && first_quantity == 4 && first_timestamp == 7);
        assert(second_price == 102 && second_quantity == 6 && second_timestamp == 7);
        assert(!buyer.getOrder(first_ask.order_id) && !buyer.getOrder(second_ask.order_id));
        assert(!first_seller.getOrder(execution.order_id));
        assert(buyer.getActiveOrders().empty());
        assert(buyer.getExposure().active_order_count == 0 && buyer.getExposure().reserved_cash == 0);
        assert(first_seller.getActiveOrders().empty() && second_seller.getActiveOrders().empty());

        const auto filled = first_seller.getOrder(first_ask.order_id);
        assert(filled && filled->order.status == OrderStatus::FILLED);
        assert(filled->order.filledQuantity() == 4);
        const auto historical = buyer.getOrder(execution.order_id);
        assert(historical && historical->executed_notional == 1016);
    }

    void testPortfolioAndExposureSnapshots()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2, 30000);
        TradingGateway buyer(exchange, 1);
        TradingGateway seller(exchange, 2);

        const auto initial = buyer.getPortfolio();
        assert(initial.initial_cash == 10000 && initial.cash == 10000 && initial.position == 0);
        assert(seller.getPortfolio().cash == 30000);
        const auto bid = buyer.submitLimitOrder(Side::BUY, 100, 10, 1);
        const auto offer = seller.submitLimitOrder(Side::SELL, 105, 3, 2);
        assert(offer.status == OrderStatus::RESTING);
        const auto reserved = buyer.getExposure();
        assert(reserved.active_order_count == 1 && reserved.reserved_cash == 1000);
        assert(reserved.outstanding_buy_quantity == 10 && reserved.outstanding_sell_quantity == 0);
        assert(seller.getExposure().outstanding_sell_quantity == 3);
        assert(seller.getExposure().outstanding_buy_quantity == 0 && seller.getExposure().reserved_cash == 0);

        auto old_order = buyer.getOrder(bid.order_id);
        auto old_active = buyer.getActiveOrders();
        assert(old_order && old_active.size() == 1);
        const auto sale = seller.submitMarketOrder(Side::SELL, 4, 3);
        assert(sale.status == OrderStatus::FILLED && sale.fills.size() == 1);
        const auto partial = buyer.getActiveOrders();
        assert(partial.size() == 1 && partial.front().order.id == bid.order_id);
        assert(partial.front().order.status == OrderStatus::PARTIALLY_FILLED);
        assert(partial.front().order.remaining_quantity == 6);
        assert(partial.front().getAverageExecutionPrice() == 100);
        assert(buyer.getExposure().outstanding_buy_quantity == 6 && buyer.getExposure().reserved_cash == 600);

        assert(old_order->order.remaining_quantity == 10 && old_active.front().order.remaining_quantity == 10);
        old_order->order.remaining_quantity = 0;
        old_active.clear();
        assert(buyer.getOrder(bid.order_id)->order.remaining_quantity == 6);
        assert(buyer.getActiveOrders().size() == 1);
        assert(reserved.reserved_cash == 1000 && initial.cash == 10000);

        const auto after_buy = buyer.getPortfolio();
        assert(after_buy.cash == 9600 && after_buy.position == 4);
        assert(after_buy.average_entry_price == 100 && after_buy.realized_pnl == 0);
        const auto after_sell = seller.getPortfolio();
        assert(after_sell.cash == 30400 && after_sell.position == -4);

        const auto cancel = buyer.cancelOrder(bid.order_id);
        assert(cancel.success && cancel.cancelled_quantity == 6);
        assert(buyer.getActiveOrders().empty() && buyer.getExposure().reserved_cash == 0);
        const auto exit_bid = seller.submitLimitOrder(Side::BUY, 104, 2, 4);
        assert(exit_bid.status == OrderStatus::RESTING);
        const auto exit = buyer.submitMarketOrder(Side::SELL, 2, 5);
        assert(exit.status == OrderStatus::FILLED);
        const auto portfolio = buyer.getPortfolio();
        assert(portfolio.cash == 9808 && portfolio.position == 2);
        assert(portfolio.average_entry_price == 100 && portfolio.realized_pnl == 8);
    }

    void testMarketSnapshots()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        registerTrader(exchange, 2);
        TradingGateway buyer(exchange, 1);
        TradingGateway seller(exchange, 2);
        const auto bid = buyer.submitLimitOrder(Side::BUY, 99, 6, 1);
        const auto ask = seller.submitLimitOrder(Side::SELL, 102, 4, 2);
        assert(bid.accepted && ask.accepted);

        auto from_buyer = buyer.getMarketSnapshot(8, 1);
        const auto from_seller = seller.getMarketSnapshot(8, 1);
        assert(from_buyer.timestamp == 8 && from_seller.timestamp == 8);
        assert(from_buyer.best_bid == 99 && from_seller.best_bid == 99);
        assert(from_buyer.best_ask == 102 && from_seller.best_ask == 102);
        assert(from_buyer.spread == 3 && from_seller.mid_price == 100.5L);
        assert(from_buyer.bids.size() == 1 && from_buyer.bids.front().quantity == 6);
        assert(from_seller.asks.size() == 1 && from_seller.asks.front().quantity == 4);
        from_buyer.bids.clear();
        assert(buyer.getMarketSnapshot(8, 1).bids.size() == 1);

        const auto execution = buyer.submitMarketOrder(Side::BUY, 4, 9);
        assert(execution.status == OrderStatus::FILLED);
        const auto top_only = seller.getMarketSnapshot(10, 0);
        assert(top_only.last_trade_price == 102 && !top_only.best_ask);
        assert(top_only.best_bid == 99 && top_only.bids.empty());
        assert(!top_only.imbalance);
    }

    void testSelfTrade()
    {
        Exchange exchange(RiskLimits{}, 100);
        registerTrader(exchange, 1);
        TradingGateway gateway(exchange, 1);
        const auto ask = gateway.submitLimitOrder(Side::SELL, 101, 3, 1);
        const auto bid = gateway.submitLimitOrder(Side::BUY, 101, 3, 2);
        assert(bid.status == OrderStatus::FILLED && bid.fills.size() == 1);
        assert(bid.fills.front().quantity == 3);
        const auto resting = gateway.getOrder(ask.order_id);
        assert(resting && resting->order.status == OrderStatus::FILLED);
        assert(gateway.getActiveOrders().empty());
        assert(gateway.getExposure().active_order_count == 0 && gateway.getExposure().reserved_cash == 0);
        assert(gateway.getPortfolio().cash == 10000 && gateway.getPortfolio().position == 0);
    }
}

int main()
{
    testBindingAndSubmission();
    testOrderAuthorization();
    testPrivateExecutionReport();
    testPortfolioAndExposureSnapshots();
    testMarketSnapshots();
    testSelfTrade();

    std::cout << "All 6 TradingGateway tests passed!\n";
}
