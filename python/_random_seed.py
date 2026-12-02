"""Explicit seed compatibility checks for the supported Python versions."""

import math
import random
from typing import Union


_Seed = Union[int, float, str, bytes, bytearray, None]


def validate_seed(
    seed: _Seed, *, allow_bool: bool = True, allow_nonfinite_float: bool = False
) -> None:
    """Validate without converting the seed or consuming random numbers."""
    if isinstance(seed, bool) and not allow_bool:
        raise TypeError("seed must not be a boolean")
    if seed is not None and not isinstance(seed, (int, float, str, bytes, bytearray)):
        raise TypeError("seed must be an int, float, str, bytes, bytearray, or None")
    if not allow_nonfinite_float and isinstance(seed, float) and not math.isfinite(seed):
        raise ValueError("seed must be finite when supplied as a float")


def make_rng(seed: _Seed, *, allow_nonfinite_float: bool = False) -> random.Random:
    """Initialize a stream from a validated seed, with stable bytes-like handling."""
    validate_seed(seed, allow_nonfinite_float=allow_nonfinite_float)
    # Python 3.10 can reject an unhashable bytearray before its seed method runs.
    return random.Random(bytes(seed) if isinstance(seed, bytearray) else seed)
