#include "orderbook.hpp"
#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace trading
{
    namespace
    {
        Quantity levelQuantity(const std::list<Order>& orders)
        {
            Quantity quantity{0};
            for(const auto& order : orders)
            {
                if(order.remaining_quantity > std::numeric_limits<Quantity>::max() - quantity)
                    throw std::overflow_error("Order book price level quantity exceeds Quantity");

                quantity += order.remaining_quantity;
            }
            return quantity;
        }

        template<typename Book>
        std::vector<PriceLevel> collectDepth(const Book& book, std::size_t max_levels)
        {
            const auto count = std::min(max_levels, book.size());
            std::vector<PriceLevel> levels;
            levels.reserve(count);

            auto level = book.begin();
            for(std::size_t i = 0; i < count; ++i, ++level)
            {
                const auto& [price, orders] = *level;
                levels.push_back({price, levelQuantity(orders)});
            }
            return levels;
        }
    }

    bool OrderBook::insert(const Order& order)
    {
        if(OrderIndex.count(order.id)!=0 ||
         order.type==OrderType::MARKET ||
          order.price<=0 ||
           order.quantity<=0 ||
            order.remaining_quantity>order.quantity ||
             order.remaining_quantity<=0)
        return false;
        
        
        if(order.side==Side::BUY)
        {
            auto& booklist=BidBook[order.price];
            booklist.push_back(order);
            OrderIndex[order.id]={order.price,std::prev(booklist.end()),Side::BUY};
        }

        else
        {
            auto& booklist=AskBook[order.price];
            booklist.push_back(order);
            OrderIndex[order.id]={order.price,std::prev(booklist.end()),Side::SELL};
        }


        return true;


    }

    bool OrderBook::remove(OrderId id)
    {
        auto loc=OrderIndex.find(id);
        if(loc==OrderIndex.end())
        return false;
        auto& booklist=(loc->second.side==Side::BUY)?BidBook[loc->second.price]:AskBook[loc->second.price];
        booklist.erase(loc->second.it);
        if(booklist.empty())
        {
            if(loc->second.side==Side::BUY)
            BidBook.erase(loc->second.price);
            if(loc->second.side==Side::SELL)
            AskBook.erase(loc->second.price);
        }
        OrderIndex.erase(loc);
        return true;
    }

    bool OrderBook::contains(OrderId id) const
    {
        return OrderIndex.find(id)!=OrderIndex.end();

    }

    const Order* OrderBook::getOrder(OrderId id) const
    {
        auto loc=OrderIndex.find(id);
        if(loc==OrderIndex.end())
        return nullptr;
        return &(*(loc->second.it));
    }

    std::size_t OrderBook::orderCount() const
    {
        return OrderIndex.size();
    }

    bool OrderBook::empty() const
    {
        return OrderIndex.size()==0;

    }

    void OrderBook::clear()
    {
        OrderIndex.clear();
        BidBook.clear();
        AskBook.clear();
    }
    std::optional<Price> OrderBook::bestBid() const
    {
        if(BidBook.size()>0)
        {
            return BidBook.begin()->first;
        }
        return std::nullopt;

    }

    std::optional<Price> OrderBook::bestAsk() const
    {
        if(AskBook.size()>0)
        {
            return AskBook.begin()->first;
        }
        return std::nullopt;

        
    }
    std::optional<Price> OrderBook::spread() const
    {
        auto bb=bestBid();
        auto ba=bestAsk();
        if(!bb || !ba)
        return std::nullopt;
        return (*ba-*bb);
    }
    Quantity OrderBook::bidVolumeAt(Price price) const
    {
        auto booklist=BidBook.find(price);
        if(booklist==BidBook.end())
        return 0;
        return levelQuantity(booklist->second);
    }
    Quantity OrderBook::askVolumeAt(Price price) const
    {
        auto booklist=AskBook.find(price);
        if(booklist==AskBook.end())
        return 0;
        return levelQuantity(booklist->second);
    }
    std::vector<PriceLevel> OrderBook::depth(Side side, std::size_t max_levels) const
    {
        switch(side)
        {
            case Side::BUY: return collectDepth(BidBook, max_levels);
            case Side::SELL: return collectDepth(AskBook, max_levels);
        }
        throw std::invalid_argument("Invalid order book side");
    }
    Order* OrderBook::frontAsk()
    {
        if(AskBook.empty())
        return nullptr;
        return &(AskBook.begin()->second.front());

    }
    Order* OrderBook::frontBid()
    {
        if(BidBook.empty())
        return nullptr;
        return &(BidBook.begin()->second.front());

    }
    std::optional<Price> OrderBook::estimateMarketBuyPrice(Quantity quantity) const
    {
    if(quantity <= 0 || AskBook.empty())
        return std::nullopt;

    Quantity remreq = quantity;
    Price p = AskBook.begin()->first;

    for(const auto& [price, orders] : AskBook)
    {
        p = price;

        for(const auto& order : orders)
        {
            if(order.remaining_quantity >= remreq)
                return p;

            remreq -= order.remaining_quantity;
        }
    }

    return p;
    }


}
