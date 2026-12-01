import trading_core as tc


def show_report(label: str, report: tc.ExecutionReport) -> None:
    print(f"{label}: order {report.order_id} {report.status.name}, "
          f"filled={report.filled_quantity}, remaining={report.remaining_quantity}")
    if not report.accepted:
        raise RuntimeError(f"Demo order rejected: {report.risk_reject_reason.name}")
    for fill in report.fills:
        print(f"  {fill.quantity} units at {fill.price} ticks (t={fill.timestamp})")


def show_market(snapshot: tc.MarketSnapshot) -> None:
    bids = [(level.price, level.quantity) for level in snapshot.bids]
    asks = [(level.price, level.quantity) for level in snapshot.asks]
    print(f"Market t={snapshot.timestamp}: bids={bids}, asks={asks}, "
          f"mid={snapshot.mid_price}, last={snapshot.last_trade_price}")


def show_portfolio(label: str, gateway: tc.TradingGateway, mark: int) -> None:
    portfolio = gateway.get_portfolio()
    equity = portfolio.cash + portfolio.position * mark
    total_pnl = equity - portfolio.initial_cash
    unrealized_pnl = total_pnl - portfolio.realized_pnl
    print(f"{label}: position={portfolio.position:+d}, cash={portfolio.cash}, "
          f"realized P&L={portfolio.realized_pnl:+.2f}, "
          f"unrealized P&L={unrealized_pnl:+.2f}, total P&L={total_pnl:+d}")


def main() -> None:
    reference_price = 100
    exchange = tc.Exchange(tc.RiskLimits(), reference_price)
    gateways = {}
    for trader_id, name in enumerate(("Alice", "Bob", "Carol"), start=1):
        if not exchange.register_trader(trader_id, 10_000):
            raise RuntimeError(f"Could not register {name}")
        gateways[name] = exchange.create_gateway(trader_id)

    alice, bob, carol = (gateways[name] for name in ("Alice", "Bob", "Carol"))
    show_report("Alice posts a bid", alice.submit_limit_order(tc.Side.BUY, 99, 3, 1))
    show_report("Bob posts an ask", bob.submit_limit_order(tc.Side.SELL, 101, 4, 2))
    show_report("Carol posts an ask", carol.submit_limit_order(tc.Side.SELL, 102, 6, 3))
    show_market(alice.get_market_snapshot(timestamp=4, depth=3))

    show_report("Alice buys at market", alice.submit_market_order(tc.Side.BUY, 7, 5))
    market = alice.get_market_snapshot(timestamp=6, depth=3)
    show_market(market)
    mark = market.last_trade_price if market.last_trade_price is not None else reference_price
    print(f"Portfolios marked at {mark} ticks")
    for name, gateway in gateways.items():
        show_portfolio(name, gateway, mark)


if __name__ == "__main__":
    main()
