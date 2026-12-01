#pragma once
#include "types.hpp"
#include "order.hpp"
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "trade.hpp"
#include <cstddef>

namespace trading
{
    struct OrderRecord
    {
        Order order{};
        Cash executed_notional{0};
        Price reservation_price{0};

        bool isActive() const
        {
            return order.status==OrderStatus::ACCEPTED || order.status==OrderStatus::RESTING || order.status==OrderStatus::PARTIALLY_FILLED;
        }

        bool isTerminal() const
        {
            return order.status==OrderStatus::CANCELLED || order.status==OrderStatus::FILLED || order.status==OrderStatus::REJECTED;
        }

        double getAverageExecutionPrice() const
        {
            if(executed_notional==0)
            return 0;
            return((double)executed_notional/(order.quantity-order.remaining_quantity));

        }
        Cash getReservedCash() const
        {
            if(order.isBuy() && isActive())
            return order.remaining_quantity*reservation_price;
            return 0;
        }
    };

    struct TraderExposure
    {
        Quantity outstanding_buy_quantity{0};
        Quantity outstanding_sell_quantity{0};
        Cash reserved_cash{0};
        std::size_t active_order_count{0};
    };
    class OrderManager
    {
        struct TraderState
        {
            TraderExposure exposure;
            std::unordered_set<OrderId> active_orders;
        };

        std::unordered_map<OrderId,OrderRecord> orders;
        std::unordered_map<TraderId,TraderState> trader_states;

        void reserveExposure(const Order& order, Price reservation_price);
        void releaseExposure(const OrderRecord& record,Quantity quantity);
        void applyFill(OrderRecord& record, Price price,Quantity quantity);



        public:

        bool registerOrder(const Order& order);
        bool acceptOrder(OrderId id,Price reservation_price);
        bool rejectOrder(OrderId id);
        bool markResting(OrderId id);
        bool cancelOrder(OrderId id);
        bool applyTrade(const Trade& trade);

        bool contains(OrderId id) const;
        const OrderRecord* getOrder(OrderId id) const;
        std::vector<OrderRecord> getActiveOrders(TraderId id) const;
        TraderExposure getExposure(TraderId id) const;
        bool ownsOrder(TraderId trader_id,OrderId order_id) const;
        bool isActive(OrderId id) const;
        std::size_t orderCount() const;
        std::size_t activeOrderCount(TraderId id) const;

        void clear();

        



    };
}
