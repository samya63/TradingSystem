import math

import trading_core as tc

from .agent import Agent, _Seed
from .informed_trader import _finite_real


_MAX_ORDER_VALUE = 2**63 - 1  # Signed 64-bit price and quantity in the gateway.


class LiquidityProvider(Agent):
    """Refresh passive quotes around a public fair value adjusted for inventory."""

    def __init__(
        self,
        trader_id: int,
        gateway: tc.TradingGateway,
        reference_price: int = 100,
        half_spread: float = 2.0,
        quote_quantity: int = 10,
        inventory_limit: int = 50,
        inventory_sensitivity: float = 0.1,
        seed: _Seed = None,
    ) -> None:
        """Configure the fallback price, spread, quote size, and inventory skew."""
        for name, value in (
            ("trader_id", trader_id),
            ("reference_price", reference_price),
            ("quote_quantity", quote_quantity),
            ("inventory_limit", inventory_limit),
        ):
            if isinstance(value, bool) or not isinstance(value, int):
                raise TypeError(f"{name} must be an integer")
            if name != "trader_id" and value <= 0:
                raise ValueError(f"{name} must be positive")

        spread = _finite_real(half_spread, "half_spread")
        sensitivity = _finite_real(inventory_sensitivity, "inventory_sensitivity")
        if spread <= 0:
            raise ValueError("half_spread must be positive")
        if inventory_sensitivity < 0:
            raise ValueError("inventory_sensitivity must be non-negative")
        if isinstance(seed, bool):
            raise TypeError("seed must not be a boolean")
        if isinstance(seed, float) and not math.isfinite(seed):
            raise ValueError("seed must be finite when supplied as a float")

        super().__init__(trader_id, gateway, seed)
        self._reference_price = reference_price
        self._half_spread = spread
        self._quote_quantity = quote_quantity
        self._inventory_limit = inventory_limit
        self._inventory_sensitivity = sensitivity

    def _fair_value(self, market: tc.MarketSnapshot) -> float:
        """Use the first available public price, falling back to the reference."""
        for price in (market.mid_price, market.last_trade_price, market.best_bid, market.best_ask):
            if price is not None:
                return price
        return self._reference_price

    def _reservation_price(self, fair_value: float, position: int) -> float:
        """Lower the quote center for long inventory and raise it for short inventory."""
        return fair_value - self._inventory_sensitivity * position

    def _quote_prices(
        self, market: tc.MarketSnapshot, position: int
    ) -> tuple[int | None, int | None]:
        """Round outward and enforce passivity and the gateway price bounds."""
        try:
            reservation = self._reservation_price(self._fair_value(market), position)
            raw_bid = reservation - self._half_spread
            raw_ask = reservation + self._half_spread
        except OverflowError:
            return None, None
        if not (math.isfinite(raw_bid) and math.isfinite(raw_ask)):
            return None, None

        bid = max(1, math.floor(raw_bid))
        ask = max(1, math.ceil(raw_ask))
        if market.best_ask is not None:
            bid = min(bid, market.best_ask - 1)
        if market.best_bid is not None:
            ask = max(ask, market.best_bid + 1)

        passive_bid = bid if 1 <= bid <= _MAX_ORDER_VALUE else None
        if passive_bid is not None:
            ask = max(ask, passive_bid + 1)
        passive_ask = ask if ask <= _MAX_ORDER_VALUE else None
        return passive_bid, passive_ask

    def _quote_quantities(self, position: int, exposure: tc.ExposureSnapshot) -> tuple[int, int]:
        """Limit each side by the inventory headroom after outstanding exposure."""
        buy_room = self._inventory_limit - position - exposure.outstanding_buy_quantity
        sell_room = self._inventory_limit + position - exposure.outstanding_sell_quantity
        return (
            max(0, min(self._quote_quantity, buy_room)),
            max(0, min(self._quote_quantity, sell_room)),
        )

    def on_step(self, timestamp: int) -> None:
        """Cancel existing orders and attempt replacement quotes in bid-then-ask order."""
        if any(not result.success for result in self.cancel_all_orders()):
            return

        market = self.get_market_snapshot(timestamp)
        position = self.get_portfolio().position
        exposure = self.get_exposure()
        bid, ask = self._quote_prices(market, position)
        buy_quantity, sell_quantity = self._quote_quantities(position, exposure)

        if bid is not None and 0 < buy_quantity <= _MAX_ORDER_VALUE:
            self.submit_limit_order(tc.Side.BUY, bid, buy_quantity, timestamp)
        # The exchange runs synchronously and the ask is also above the proposed bid.
        if ask is not None and 0 < sell_quantity <= _MAX_ORDER_VALUE:
            self.submit_limit_order(tc.Side.SELL, ask, sell_quantity, timestamp)
