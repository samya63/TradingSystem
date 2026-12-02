import math
import random
from abc import ABC, abstractmethod
from typing import Union


_Seed = Union[int, float, str, bytes, bytearray, None]


def _finite_float(value: float, name: str) -> float:
    try:
        if math.isfinite(value):
            return float(value)
    except (TypeError, ValueError, OverflowError):
        pass
    raise ValueError(f"{name} must be a finite number")


class FundamentalModel(ABC):
    """A hidden fundamental value with its own simulation clock and RNG."""

    def __init__(self, initial_value: float, volatility: float, seed: _Seed = None) -> None:
        initial_value = _finite_float(initial_value, "initial_value")
        volatility = _finite_float(volatility, "volatility")
        if initial_value <= 0.0:
            raise ValueError("initial_value must be strictly positive")
        if volatility < 0.0:
            raise ValueError("volatility must be non-negative")

        if isinstance(seed, float) and not math.isfinite(seed):
            raise ValueError("seed must be finite when supplied as a float")
        try:
            self._rng = random.Random(seed)
        except TypeError as error:
            raise ValueError("seed must be None, an int, a float, a str, bytes, or bytearray") from error
        self._initial_value = initial_value
        self._volatility = volatility
        self._F_t = initial_value
        self._time = 0.0
        self._initial_rng_state = self._rng.getstate()

    def reset(self) -> None:
        """Restore the initial value, clock, and random sequence."""
        self._F_t = self._initial_value
        self._time = 0.0
        self._rng.setstate(self._initial_rng_state)

    def get_time(self) -> float:
        """Return the elapsed simulation time."""
        return self._time

    def get_value(self) -> float:
        """Return the current fundamental value."""
        return self._F_t

    @abstractmethod
    def step(self, dt: float = 1.0) -> float:
        """Advance by dt and return the updated value.

        The base implementation validates and normalizes dt for subclasses.
        """
        dt = _finite_float(dt, "dt")
        if dt <= 0.0:
            raise ValueError("dt must be strictly positive")
        return dt

    def _candidate_time(self, dt: float) -> float:
        candidate = self._time + dt
        if not math.isfinite(candidate):
            raise OverflowError("elapsed simulation time is not finite")
        return candidate


class RandomWalk(FundamentalModel):
    """Arithmetic random walk with a minimum value."""

    def __init__(
        self,
        initial_value: float,
        drift: float = 0.0,
        volatility: float = 1.0,
        min_value: float = 1.0,
        seed: _Seed = None,
    ) -> None:
        super().__init__(initial_value, volatility, seed)
        self._drift = _finite_float(drift, "drift")
        self._min_value = _finite_float(min_value, "min_value")
        if self._min_value <= 0.0:
            raise ValueError("min_value must be strictly positive")
        if self._initial_value < self._min_value:
            raise ValueError("initial_value must be at least min_value")

    def step(self, dt: float = 1.0) -> float:
        """Advance the walk by dt and return the floored value."""
        dt = super().step(dt)
        next_time = self._candidate_time(dt)
        z = self._rng.gauss(0.0, 1.0)
        next_value = self._F_t + self._drift * dt + self._volatility * math.sqrt(dt) * z
        if not math.isfinite(next_value):
            raise OverflowError("random walk fundamental value is not finite")

        self._F_t = max(self._min_value, next_value)
        self._time = next_time
        return self._F_t


class GeometricBrownianMotion(FundamentalModel):
    """Geometric Brownian motion with an exact exponential transition."""

    def __init__(
        self,
        initial_value: float,
        drift: float = 0.0,
        volatility: float = 0.01,
        seed: _Seed = None,
    ) -> None:
        super().__init__(initial_value, volatility, seed)
        self._drift = _finite_float(drift, "drift")

    def step(self, dt: float = 1.0) -> float:
        """Advance by dt and return the strictly positive fundamental value."""
        dt = super().step(dt)
        next_time = self._candidate_time(dt)
        z = self._rng.gauss(0.0, 1.0)
        variance_term = (0.5 * self._volatility) * self._volatility
        exponent = (self._drift - variance_term) * dt + self._volatility * math.sqrt(dt) * z
        if not math.isfinite(exponent):
            raise OverflowError("GBM exponent is not finite")
        next_value = self._F_t * math.exp(exponent)
        if not math.isfinite(next_value):
            raise OverflowError("GBM fundamental value is not finite")
        if next_value == 0.0:
            raise FloatingPointError("GBM fundamental value underflowed to zero")

        self._F_t = next_value
        self._time = next_time
        return self._F_t


class MeanReverting(FundamentalModel):
    """Floored Euler–Maruyama discretization of an Ornstein–Uhlenbeck process."""

    def __init__(
        self,
        initial_value: float,
        long_term_mean: float,
        reversion_speed: float = 0.1,
        volatility: float = 1.0,
        min_value: float = 1.0,
        seed: _Seed = None,
    ) -> None:
        super().__init__(initial_value, volatility, seed)
        self._long_term_mean = _finite_float(long_term_mean, "long_term_mean")
        self._reversion_speed = _finite_float(reversion_speed, "reversion_speed")
        self._min_value = _finite_float(min_value, "min_value")
        if self._reversion_speed <= 0.0:
            raise ValueError("reversion_speed must be strictly positive")
        if self._min_value <= 0.0:
            raise ValueError("min_value must be strictly positive")
        if self._initial_value < self._min_value:
            raise ValueError("initial_value must be at least min_value")
        if self._long_term_mean < self._min_value:
            raise ValueError("long_term_mean must be at least min_value")

    def step(self, dt: float = 1.0) -> float:
        """Advance by dt with reversion_speed * dt in (0, 1]."""
        dt = super().step(dt)
        reversion = self._reversion_speed * dt
        if not 0.0 < reversion <= 1.0:
            raise ValueError("reversion_speed * dt must be in (0, 1]")
        next_time = self._candidate_time(dt)
        z = self._rng.gauss(0.0, 1.0)
        difference = self._long_term_mean - self._F_t
        # Start from the nearer endpoint to avoid cancellation for large reversion steps.
        if reversion <= 0.5:
            deterministic = self._F_t + reversion * difference
        else:
            deterministic = self._long_term_mean - (1.0 - reversion) * difference
        next_value = deterministic + self._volatility * math.sqrt(dt) * z
        if not math.isfinite(next_value):
            raise OverflowError("mean-reverting fundamental value is not finite")

        self._F_t = max(self._min_value, next_value)
        self._time = next_time
        return self._F_t
