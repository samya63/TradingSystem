from typing import TYPE_CHECKING, Any

from .fundamental import FundamentalModel, GeometricBrownianMotion, MeanReverting, RandomWalk

if TYPE_CHECKING:
    from .recorder import MarketRecorder, RecorderConfig
    from .simulator import (
        MarketSimulator, PrivateSignalReceiver, SimulationEvent, SimulatorConfig, SimulatorState, TraderInfo,
    )

__all__ = [
    "FundamentalModel",
    "RandomWalk",
    "GeometricBrownianMotion",
    "MeanReverting",
    "MarketSimulator",
    "MarketRecorder",
    "RecorderConfig",
    "PrivateSignalReceiver",
    "SimulationEvent",
    "SimulatorConfig",
    "SimulatorState",
    "TraderInfo",
]


def __getattr__(name: str) -> Any:
    # Named fundamental imports remain usable without the native exchange extension.
    if name in ("MarketRecorder", "RecorderConfig"):
        from . import recorder

        return getattr(recorder, name)
    if name in ("MarketSimulator", "PrivateSignalReceiver", "SimulationEvent",
                "SimulatorConfig", "SimulatorState", "TraderInfo"):
        from . import simulator

        return getattr(simulator, name)
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")
