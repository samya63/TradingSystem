import math
from collections.abc import Sequence
from numbers import Real

import trading_core as tc

from .agent import Agent


class NoiseTrader(Agent):
    def __init__(
        self,
        trader_id,
        gateway,
        reference_price=100,
        min_quantity=1,
        max_quantity=10,
        max_price_offset=5,
        action_weights=None,
        seed=None
    ):
        for name, value in (
            ("trader_id", trader_id),
            ("reference_price", reference_price),
            ("min_quantity", min_quantity),
            ("max_quantity", max_quantity),
            ("max_price_offset", max_price_offset),
        ):
            if isinstance(value, bool) or not isinstance(value, int):
                raise TypeError(f"{name} must be an integer")
        if reference_price <= 0:
            raise ValueError("reference_price must be positive")
        if min_quantity <= 0 or max_quantity < min_quantity:
            raise ValueError("quantities must satisfy 1 <= min_quantity <= max_quantity")
        if max_price_offset < 0:
            raise ValueError("max_price_offset must be non-negative")
        if isinstance(seed, bool):
            raise TypeError("seed must not be a boolean")
        if isinstance(seed, float) and not math.isfinite(seed):
            raise ValueError("seed must be finite when supplied as a float")

        if action_weights is None:
            weights = [20, 20, 20, 20, 10, 10]
        else:
            if not isinstance(action_weights, Sequence) or isinstance(
                action_weights, (str, bytes, bytearray)
            ):
                raise TypeError("action_weights must be a sequence of real numbers")
            weights = list(action_weights)

        if len(weights) != 6:
            raise ValueError("action_weights must contain exactly six values")
        if any(isinstance(weight, bool) or not isinstance(weight, Real) for weight in weights):
            raise TypeError("action_weights must contain real numbers")
        try:
            valid_weights = all(math.isfinite(weight) and weight >= 0 for weight in weights)
            total = sum(weights)
            valid_total = math.isfinite(total) and total > 0
        except OverflowError as error:
            raise ValueError("action_weights and their sum must be finite") from error
        if not valid_weights or not valid_total:
            raise ValueError(
                "action_weights must be finite and non-negative with a positive finite sum"
            )

        super().__init__(trader_id, gateway, seed)
        self._reference_price = reference_price
        self._min_quantity = min_quantity
        self._max_quantity = max_quantity
        self._max_price_offset = max_price_offset
        self._action_weights = weights

    def _get_limit_price(self, side: tc.Side, timestamp: int) -> int | None:
        market = self.get_market_snapshot(timestamp)
        best_bid = market.best_bid
        best_ask = market.best_ask
        if market.mid_price is not None:
            anchor = market.mid_price
        elif market.last_trade_price is not None:
            anchor = market.last_trade_price
        elif best_bid is not None:
            anchor = best_bid
        elif best_ask is not None:
            anchor = best_ask
        else:
            anchor = self._reference_price

        offset = self._rng.randint(0, self._max_price_offset)
        if side == tc.Side.BUY:
            candidate = (best_bid if best_bid is not None else math.floor(anchor)) - offset
            price = max(1, candidate)
            if best_ask is not None:
                price = min(price, best_ask - 1)
            return price if price >= 1 else None

        if side == tc.Side.SELL:
            candidate = (best_ask if best_ask is not None else math.ceil(anchor)) + offset
            price = max(1, candidate)
            if best_bid is not None:
                price = max(price, best_bid + 1)
            return price

        return None

    def on_step(self, timestamp: int) -> None:
        action = self._rng.choices(range(6), weights=self._action_weights, k=1)[0]
        if action < 4:
            quantity = self._rng.randint(self._min_quantity, self._max_quantity)
            if action == 0:
                self.submit_market_order(tc.Side.BUY, quantity, timestamp)
            elif action == 1:
                self.submit_market_order(tc.Side.SELL, quantity, timestamp)
            else:
                side = tc.Side.BUY if action == 2 else tc.Side.SELL
                price = self._get_limit_price(side, timestamp)
                if price is not None:
                    self.submit_limit_order(side, price, quantity, timestamp)

        elif action == 4:
            order_ids = sorted(snapshot.order.id for snapshot in self.get_active_orders())
            if order_ids:
                self.cancel_order(self._rng.choice(order_ids))
