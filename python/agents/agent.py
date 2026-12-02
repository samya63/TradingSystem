import math
from abc import ABC, abstractmethod
from collections.abc import Callable
from numbers import Real
from typing import Optional

import trading_core as tc

from _random_seed import _Seed, make_rng


class Agent(ABC):
    """Base class for a trader scheduled by the simulator.

    The simulator must supply the trader's registered ID and matching gateway.
    The gateway does not expose its bound ID for the agent to verify.
    The base class accepts standard Random seed types, including bool as an int.
    Concrete strategies may enforce a narrower contract.
    """

    def __init__(self, trader_id: int, gateway: tc.TradingGateway, seed: _Seed = None) -> None:
        if not isinstance(trader_id, int):
            raise TypeError("trader_id must be an integer")
        if not 0 <= trader_id < 2**64:
            raise ValueError("trader_id must be in the unsigned 64-bit range")
        if not isinstance(gateway, tc.TradingGateway):
            raise TypeError("gateway must be a TradingGateway")

        self._trader_id = trader_id
        self._gateway = gateway
        self._rng = make_rng(seed, allow_nonfinite_float=True)
        self._diagnostic_sink: Callable[[str, float], None] | None = None

    def get_trader_id(self) -> int:
        """Return the agent's trader ID."""
        return self._trader_id

    def get_market_snapshot(self, timestamp: int, depth: int = 5) -> tc.MarketSnapshot:
        """Return public market data with up to depth price levels per side."""
        return self._gateway.get_market_snapshot(timestamp, depth)

    def get_portfolio(self) -> tc.PortfolioSnapshot:
        """Return this trader's portfolio snapshot."""
        return self._gateway.get_portfolio()

    def get_exposure(self) -> tc.ExposureSnapshot:
        """Return this trader's outstanding exposure and cash reservations."""
        return self._gateway.get_exposure()

    def get_active_orders(self) -> list[tc.OrderSnapshot]:
        """Return snapshots of this trader's active orders."""
        return self._gateway.get_active_orders()

    def get_order(self, order_id: int) -> Optional[tc.OrderSnapshot]:
        """Return this trader's order snapshot, or None if unavailable."""
        return self._gateway.get_order(order_id)

    def submit_limit_order(
        self, side: tc.Side, price: int, quantity: int, timestamp: int
    ) -> tc.ExecutionReport:
        """Submit a limit order and return the gateway's execution report."""
        return self._gateway.submit_limit_order(side, price, quantity, timestamp)

    def submit_market_order(
        self, side: tc.Side, quantity: int, timestamp: int
    ) -> tc.ExecutionReport:
        """Submit a market order and return the gateway's execution report."""
        return self._gateway.submit_market_order(side, quantity, timestamp)

    def cancel_order(self, order_id: int) -> tc.CancelResult:
        """Request cancellation of this trader's order."""
        return self._gateway.cancel_order(order_id)

    def cancel_all_orders(self) -> list[tc.CancelResult]:
        """Attempt to cancel each active order and return every result."""
        active_orders = self.get_active_orders()
        return [self.cancel_order(snapshot.order.id) for snapshot in active_orders]

    def record_diagnostic(self, name: str, value: float) -> None:
        """Publish a finite numeric indicator when diagnostic recording is active."""
        if not isinstance(name, str):
            raise TypeError("diagnostic name must be a string")
        if not name.strip():
            raise ValueError("diagnostic name must not be empty")
        if isinstance(value, bool) or not isinstance(value, Real):
            raise TypeError("diagnostic value must be a real number")
        try:
            number = float(value)
        except OverflowError as error:
            raise ValueError("diagnostic value must be finite") from error
        if not math.isfinite(number):
            raise ValueError("diagnostic value must be finite")
        if self._diagnostic_sink is not None:
            self._diagnostic_sink(name, number)

    @abstractmethod
    def on_step(self, timestamp: int) -> None:
        """Act when scheduled by the simulator at the given exchange timestamp."""
