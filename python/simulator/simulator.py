"""Trusted, single-threaded orchestration for a market simulation."""

from __future__ import annotations

import math
from bisect import bisect_right
from collections.abc import Callable, Mapping
from dataclasses import dataclass, field
from enum import Enum
from hashlib import sha256
from itertools import accumulate
from numbers import Real
from random import Random
from typing import TYPE_CHECKING, Any, Protocol, runtime_checkable

import trading_core as tc
from agents.agent import Agent, _Seed

from .fundamental import FundamentalModel

if TYPE_CHECKING:
    from .recorder import MarketRecorder


def _positive_real(value: float, name: str) -> float:
    if isinstance(value, bool) or not isinstance(value, Real):
        raise TypeError(f"{name} must be a real number")
    try:
        number = float(value)
    except OverflowError as error:
        raise ValueError(f"{name} must be finite and positive") from error
    if not math.isfinite(number) or number <= 0:
        raise ValueError(f"{name} must be finite and positive")
    return number


def _bounded_integer(value: int, name: str, minimum: int, maximum: int) -> None:
    if isinstance(value, bool) or not isinstance(value, int):
        raise TypeError(f"{name} must be an integer")
    if not minimum <= value <= maximum:
        raise ValueError(f"{name} must be between {minimum} and {maximum}")


@dataclass(frozen=True)
class SimulatorConfig:
    """Headless simulation settings. The exchange validates and copies risk limits."""

    initial_reference_price: int = 100
    risk_limits: tc.RiskLimits = field(default_factory=tc.RiskLimits)
    seed: int = 0
    time_step: float = 1.0

    def __post_init__(self) -> None:
        _bounded_integer(self.initial_reference_price, "initial_reference_price", 1, 2**63 - 1)
        if not isinstance(self.risk_limits, tc.RiskLimits):
            raise TypeError("risk_limits must be a RiskLimits")
        if isinstance(self.seed, bool) or not isinstance(self.seed, int):
            raise TypeError("seed must be an integer")
        object.__setattr__(self, "time_step", _positive_real(self.time_step, "time_step"))


class SimulatorState(Enum):
    """Setup is mutable; running seals registration; failure requires rebuilding."""

    SETUP = "setup"
    RUNNING = "running"
    FAILED = "failed"


@dataclass(frozen=True)
class SimulationEvent:
    """Immutable event summary for trusted callers."""

    event_index: int
    timestamp: int
    time: float
    trader_id: int
    agent_type: str
    fundamental_value: float


@dataclass(frozen=True)
class TraderInfo:
    """Registered trader metadata for trusted callers."""

    trader_id: int
    agent_type: str
    activation_weight: float


@runtime_checkable
class PrivateSignalReceiver(Protocol):
    """Opt-in capability for receiving one private estimate before activation."""

    def get_signal_noise(self) -> float: ...

    def receive_signal(self, signal: float, timestamp: int) -> None: ...


@dataclass(frozen=True)
class _Registration:
    agent: Agent
    gateway: tc.TradingGateway
    activation_weight: float
    signal_rng: Random
    seed: _Seed


class MarketSimulator:
    """Own the exchange, model, and independent RNG streams for trusted orchestration."""

    def __init__(
        self,
        config: SimulatorConfig,
        fundamental_factory: Callable[[int], FundamentalModel],
    ) -> None:
        """Build an exchange and a fresh fundamental model using a derived seed."""
        if not isinstance(config, SimulatorConfig):
            raise TypeError("config must be a SimulatorConfig")
        if not callable(fundamental_factory):
            raise TypeError("fundamental_factory must be callable")
        self._config = config
        self._exchange = tc.Exchange(config.risk_limits, config.initial_reference_price)
        self._fundamental = fundamental_factory(self._derive_seed("fundamental"))
        if not isinstance(self._fundamental, FundamentalModel):
            raise TypeError("fundamental_factory must return a FundamentalModel")
        if self._fundamental.get_time() != 0:
            raise ValueError("fundamental_factory must return a model at time zero")
        _positive_real(self._fundamental.get_value(), "initial fundamental value")

        self._scheduler_rng = Random(self._derive_seed("scheduler"))
        self._registrations: dict[int, _Registration] = {}
        self._registering = False
        self._stepping = False
        self._recorder: MarketRecorder | None = None
        self._event_sink: Callable[[SimulationEvent], None] | None = None
        self._scheduled_ids: tuple[int, ...] = ()
        self._cumulative_weights: tuple[int, ...] = ()
        self._state = SimulatorState.SETUP
        self._time = 0.0
        self._event_count = 0
        self._timestamp = 0

    def _derive_seed(self, stream: str, trader_id: int | None = None) -> int:
        """Hash versioned ASCII fields into a seed without drawing from another stream."""
        identity = "" if trader_id is None else str(trader_id)
        key = f"tradingsystem:v1:{self._config.seed:x}:{stream}:{identity}"
        return int.from_bytes(sha256(key.encode("ascii")).digest(), "big")

    @property
    def state(self) -> SimulatorState:
        """Return the simulator lifecycle state."""
        return self._state

    @property
    def time(self) -> float:
        """Return elapsed simulation time."""
        return self._time

    @property
    def event_count(self) -> int:
        """Return the number of successfully completed simulation events."""
        return self._event_count

    @property
    def timestamp(self) -> int:
        """Return the exchange timestamp, measured in simulation events."""
        return self._timestamp

    @property
    def trader_ids(self) -> tuple[int, ...]:
        """Return successfully registered trader IDs in registration order."""
        return tuple(self._registrations)

    @property
    def agent_count(self) -> int:
        """Return the number of successfully registered agents."""
        return len(self._registrations)

    @property
    def fundamental_value(self) -> float:
        """Return the current fundamental value for trusted callers."""
        return self._fundamental.get_value()

    def get_market_snapshot(self, depth: int = 5) -> tc.MarketSnapshot:
        """Read the public market at the current tick through a registered gateway."""
        _bounded_integer(depth, "depth", 0, 2**64 - 1)
        registration = next(iter(self._registrations.values()), None)
        if registration is None:
            raise RuntimeError("market inspection requires a registered trader")
        return registration.gateway.get_market_snapshot(self._timestamp, depth)

    def get_trader_info(self) -> tuple[TraderInfo, ...]:
        """Return immutable metadata in registration order."""
        return tuple(
            TraderInfo(trader_id, type(entry.agent).__name__, entry.activation_weight)
            for trader_id, entry in self._registrations.items()
        )

    def _gateway_for(self, trader_id: int) -> tc.TradingGateway:
        _bounded_integer(trader_id, "trader_id", 0, 2**64 - 1)
        return self._registrations[trader_id].gateway

    def get_portfolio(self, trader_id: int) -> tc.PortfolioSnapshot:
        """Read the registered trader's portfolio snapshot."""
        return self._gateway_for(trader_id).get_portfolio()

    def get_exposure(self, trader_id: int) -> tc.ExposureSnapshot:
        """Read the registered trader's outstanding exposure snapshot."""
        return self._gateway_for(trader_id).get_exposure()

    def get_active_orders(self, trader_id: int) -> tuple[tc.OrderSnapshot, ...]:
        """Read the trader's active order snapshots in order-ID order."""
        return tuple(sorted(
            self._gateway_for(trader_id).get_active_orders(), key=lambda item: item.order.id
        ))

    def set_event_sink(self, sink: Callable[[SimulationEvent], None] | None) -> None:
        """Attach or detach a trusted read-only callback between events.

        The callback runs after an event commits. Errors propagate and stop the
        current call while the simulator remains running.
        """
        if self._stepping or self._registering:
            raise RuntimeError("event sink can be changed only outside events and registration")
        if sink is not None and not callable(sink):
            raise TypeError("event sink must be callable or None")
        self._event_sink = sink

    def run(self, num_events: int) -> None:
        """Execute a bounded batch without retaining event results. Zero is a no-op."""
        if isinstance(num_events, bool) or not isinstance(num_events, int):
            raise TypeError("num_events must be an integer")
        if num_events < 0:
            raise ValueError("num_events must be non-negative")
        for _ in range(num_events):
            self.step()

    def start(self) -> None:
        """Seal registration without advancing the clock or scheduling an event."""
        if self._state is not SimulatorState.SETUP or self._registering:
            raise RuntimeError("start is available only during setup outside registration")
        if not self._registrations:
            raise RuntimeError("cannot start without registered agents")

        self._scheduled_ids = tuple(sorted(self._registrations))
        ratios = [
            self._registrations[trader_id].activation_weight.as_integer_ratio()
            for trader_id in self._scheduled_ids
        ]
        # Binary float denominators are powers of two, so this preserves exact ratios.
        denominator = max(divisor for _, divisor in ratios)
        self._cumulative_weights = tuple(accumulate(
            numerator * (denominator // divisor) for numerator, divisor in ratios
        ))
        if self._recorder is not None:
            self._recorder._initial_snapshot()
        self._state = SimulatorState.RUNNING

    def step(self) -> SimulationEvent:
        """Advance the model and complete exactly one scheduled activation."""
        if self._state is not SimulatorState.RUNNING or self._stepping:
            raise RuntimeError("step requires a running simulator outside an activation")

        recorder = self._recorder
        if recorder is not None and not recorder._config.enabled:
            recorder = None
        if recorder is not None:
            recorder._between_events()
        self._stepping = True
        event_index = self._event_count + 1
        delivered_signal = None
        diagnostics: list[tuple[str, float]] | None = None
        trader_id = None
        try:
            timestamp = self._timestamp + 1
            if timestamp >= 2**64:
                raise OverflowError("exchange timestamp exceeds the unsigned 64-bit range")
            elapsed = timestamp * self._config.time_step
            if not math.isfinite(elapsed) or elapsed <= self._time:
                raise OverflowError("elapsed time cannot advance as a finite float")
            self._timestamp = timestamp
            self._time = elapsed

            fundamental = _positive_real(
                self._fundamental.step(self._config.time_step), "fundamental value"
            )
            draw = self._scheduler_rng.randrange(self._cumulative_weights[-1])
            trader_id = self._scheduled_ids[bisect_right(self._cumulative_weights, draw)]
            registration = self._registrations[trader_id]
            agent = registration.agent
            if isinstance(agent, PrivateSignalReceiver):
                noise = agent.get_signal_noise()
                if not math.isfinite(noise) or noise < 0:
                    raise ValueError("signal noise must be finite and non-negative")
                signal = fundamental
                if noise != 0:
                    signal += noise * registration.signal_rng.gauss(0.0, 1.0)
                if not math.isfinite(signal):
                    raise OverflowError("private signal is not finite")
                agent.receive_signal(signal, timestamp)
                delivered_signal = signal
            if recorder is not None and recorder._wants("diagnostics"):
                diagnostics = []
                agent._diagnostic_sink = lambda name, value: diagnostics.append((name, value))
                try:
                    agent.on_step(timestamp)
                finally:
                    agent._diagnostic_sink = None
            else:
                agent.on_step(timestamp)

            event = SimulationEvent(
                event_index, timestamp, elapsed, trader_id,
                type(agent).__name__, fundamental,
            )
            self._event_count = event.event_index
        except BaseException:
            # Exchange and model mutations during the attempted event are not reversible.
            self._state = SimulatorState.FAILED
            if recorder is not None:
                try:
                    recorder._failed(event_index, trader_id, delivered_signal, diagnostics)
                except BaseException as recording_error:
                    # Preserve the original execution exception.
                    recorder._abort(recording_error)
            raise
        else:
            if recorder is not None:
                recorder._completed(event, delivered_signal, diagnostics)
            if self._event_sink is not None:
                self._event_sink(event)
            return event
        finally:
            self._stepping = False

    def add_agent(
        self,
        trader_id: int,
        agent_factory: Callable[..., Agent],
        initial_cash: int,
        *,
        agent_kwargs: Mapping[str, Any] | None = None,
        seed: _Seed = None,
        activation_weight: float = 1.0,
    ) -> Agent:
        """Build an agent with its own gateway and store its scheduling metadata."""
        if self._state is not SimulatorState.SETUP or self._registering:
            raise RuntimeError("agents can be added only during setup outside registration")
        _bounded_integer(trader_id, "trader_id", 0, 2**64 - 1)
        _bounded_integer(initial_cash, "initial_cash", 0, 2**63 - 1)
        if trader_id in self._registrations:
            raise ValueError(f"trader_id {trader_id} is already registered")
        if not callable(agent_factory):
            raise TypeError("agent_factory must be callable")
        weight = _positive_real(activation_weight, "activation_weight")
        if seed is not None:
            if isinstance(seed, bool) or not isinstance(seed, (int, float, str, bytes, bytearray)):
                raise TypeError("seed must be an int, float, str, bytes, bytearray, or None")
            if isinstance(seed, float) and not math.isfinite(seed):
                raise ValueError("seed must be finite when supplied as a float")
        else:
            seed = self._derive_seed("agent", trader_id)

        if agent_kwargs is not None and not isinstance(agent_kwargs, Mapping):
            raise TypeError("agent_kwargs must be a mapping")
        kwargs = {} if agent_kwargs is None else dict(agent_kwargs)
        if any(not isinstance(key, str) for key in kwargs):
            raise TypeError("agent_kwargs keys must be strings")
        if kwargs.keys() & {"trader_id", "gateway", "seed"}:
            raise ValueError("agent_kwargs cannot override trader_id, gateway, or seed")

        self._registering = True
        try:
            if not self._exchange.register_trader(trader_id, initial_cash):
                raise RuntimeError(f"exchange refused to register trader {trader_id}")
            gateway = self._exchange.create_gateway(trader_id)
            agent = agent_factory(trader_id, gateway, seed=seed, **kwargs)
            if not isinstance(agent, Agent):
                raise TypeError("agent_factory must return an Agent")
            if agent.get_trader_id() != trader_id or agent._gateway is not gateway:
                raise ValueError("agent_factory must preserve the supplied trader ID and gateway")
            self._registrations[trader_id] = _Registration(
                agent, gateway, weight, Random(self._derive_seed("signal", trader_id)),
                bytes(seed) if isinstance(seed, bytearray) else seed,
            )
        except BaseException:
            # The exchange has no trader-removal API and the factory may have placed orders.
            self._state = SimulatorState.FAILED
            raise
        finally:
            self._registering = False
        return agent
