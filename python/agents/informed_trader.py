import math
from numbers import Real

import trading_core as tc

from .agent import Agent, _Seed


def _finite_real(value: float, name: str) -> float:
    if isinstance(value, bool) or not isinstance(value, Real):
        raise TypeError(f"{name} must be a real number")
    try:
        number = float(value)
    except OverflowError as error:
        raise ValueError(f"{name} must be finite") from error
    if not math.isfinite(number):
        raise ValueError(f"{name} must be finite")
    return number


class InformedTrader(Agent):
    """Trade against the best quote using a private, simulator-supplied estimate."""

    def __init__(
        self,
        trader_id: int,
        gateway: tc.TradingGateway,
        signal_noise: float = 2.0,
        min_edge: float = 2.0,
        min_quantity: int = 1,
        max_quantity: int = 10,
        seed: _Seed = None,
    ) -> None:
        """Configure the signal noise, minimum edge, and inclusive order size range."""
        signal_noise = _finite_real(signal_noise, "signal_noise")
        min_edge = _finite_real(min_edge, "min_edge")
        if signal_noise < 0 or min_edge < 0:
            raise ValueError("signal_noise and min_edge must be non-negative")
        for name, value in (
            ("trader_id", trader_id),
            ("min_quantity", min_quantity),
            ("max_quantity", max_quantity),
        ):
            if isinstance(value, bool) or not isinstance(value, int):
                raise TypeError(f"{name} must be an integer")
        if not 1 <= min_quantity <= max_quantity:
            raise ValueError("quantities must satisfy 1 <= min_quantity <= max_quantity")
        if isinstance(seed, bool):
            raise TypeError("seed must not be a boolean")
        if isinstance(seed, float) and not math.isfinite(seed):
            raise ValueError("seed must be finite when supplied as a float")

        super().__init__(trader_id, gateway, seed)
        self._signal_noise = signal_noise
        self._min_edge = min_edge
        self._min_quantity = min_quantity
        self._max_quantity = max_quantity
        self._signal: float | None = None
        self._signal_timestamp: int | None = None

    def get_signal_noise(self) -> float:
        """Return the standard deviation the simulator should use for signal noise."""
        return self._signal_noise

    def receive_signal(self, signal: float, timestamp: int) -> None:
        """Store a private estimate, rejecting delivery older than the latest one."""
        signal = _finite_real(signal, "signal")
        if isinstance(timestamp, bool) or not isinstance(timestamp, int):
            raise TypeError("timestamp must be an integer")
        if not 0 <= timestamp < 2**64:
            raise ValueError("timestamp must be in the unsigned 64-bit range")
        if self._signal_timestamp is not None and timestamp < self._signal_timestamp:
            raise ValueError("signal timestamp precedes the latest delivery")

        self._signal = signal
        self._signal_timestamp = timestamp

    def on_step(self, timestamp: int) -> None:
        """Consume the current signal and attempt at most one best-level market order."""
        signal = self._signal
        if signal is None or timestamp != self._signal_timestamp:
            return
        self._signal = None

        market = self.get_market_snapshot(timestamp, depth=1)
        asks, bids = market.asks, market.bids
        if asks and signal - asks[0].price > self._min_edge:
            side, level = tc.Side.BUY, asks[0]
        elif bids and bids[0].price - signal > self._min_edge:
            side, level = tc.Side.SELL, bids[0]
        else:
            return

        quantity = min(self._rng.randint(self._min_quantity, self._max_quantity), level.quantity)
        if quantity > 0:
            self.submit_market_order(side, quantity, timestamp)
