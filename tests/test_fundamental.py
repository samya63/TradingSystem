import math
import random
import sys
import unittest

from simulator import FundamentalModel, GeometricBrownianMotion, MeanReverting, RandomWalk
from simulator import fundamental


MODELS = (
    (RandomWalk, {}),
    (GeometricBrownianMotion, {}),
    (MeanReverting, {"long_term_mean": 100.0}),
)


class FundamentalModelTests(unittest.TestCase):
    def test_abstract_base_and_package_exports(self):
        with self.assertRaises(TypeError):
            FundamentalModel(100, 1)
        for model_class in (FundamentalModel, RandomWalk, GeometricBrownianMotion, MeanReverting):
            self.assertIs(getattr(fundamental, model_class.__name__), model_class)

    def test_initial_values_and_fractional_time(self):
        for model_class, options in MODELS:
            with self.subTest(model=model_class.__name__):
                model = model_class(100, volatility=0, **options)
                self.assertIsInstance(model.get_value(), float)
                self.assertIsInstance(model.get_time(), float)
                self.assertEqual((model.get_value(), model.get_time()), (100.0, 0.0))
                self.assertEqual(model.step(), 100.0)
                self.assertEqual(model.step(0.25), 100.0)
                self.assertEqual(model.step(0.5), 100.0)
                self.assertEqual(model.get_time(), 1.75)

    def test_seeded_models_use_independent_rngs(self):
        increments = (0.25, 1.0, 2.0, 0.5, 0.125)
        global_state = random.getstate()
        for model_class, options in MODELS:
            with self.subTest(model=model_class.__name__):
                first = model_class(100, seed=42, **options)
                second = model_class(100, seed=42, **options)
                self.assertIsNot(first._rng, second._rng)
                first_path = [first.step(dt) for dt in increments]
                self.assertNotEqual(first_path[0], 100.0)
                self.assertEqual(second.get_time(), 0.0)
                self.assertEqual(first_path, [second.step(dt) for dt in increments])
        self.assertEqual(random.getstate(), global_state)

    def test_bytearray_and_bytes_seeds_produce_the_same_path(self):
        for model_class, options in MODELS:
            with self.subTest(model=model_class.__name__):
                binary = model_class(100, seed=b"fundamental", **options)
                mutable = model_class(100, seed=bytearray(b"fundamental"), **options)
                self.assertEqual([binary.step() for _ in range(5)],
                                 [mutable.step() for _ in range(5)])

    def test_reset_replays_trajectory_with_given_or_unset_seed(self):
        increments = (0.5, 0.25, 1.5, 0.125, 0.25)
        for model_class, options in MODELS:
            for seed in (71, None):
                with self.subTest(model=model_class.__name__, seed=seed):
                    model = model_class(100, seed=seed, **options)
                    first_path = [model.step(dt) for dt in increments]
                    model.reset()
                    self.assertEqual((model.get_value(), model.get_time()), (100.0, 0.0))
                    self.assertEqual(first_path, [model.step(dt) for dt in increments])

    def test_random_walk_drift_and_floor(self):
        model = RandomWalk(100, drift=2, volatility=0)
        self.assertEqual([model.step(dt) for dt in (1, 1, 0.5, 2)], [102, 104, 105, 109])
        floored = RandomWalk(2, drift=-4, volatility=0, min_value=1.25)
        self.assertEqual(floored.step(), 1.25)
        self.assertEqual(floored.step(0.5), 1.25)
        self.assertEqual(floored.get_time(), 1.5)

    def test_random_walk_seeded_diffusion(self):
        dt = 0.25
        model = RandomWalk(100, drift=2, volatility=3, seed=7)
        z = random.Random(7).gauss(0.0, 1.0)
        self.assertAlmostEqual(model.step(dt), 100 + 2 * dt + 3 * math.sqrt(dt) * z)

    def test_gbm_deterministic_exponential_growth_and_decay(self):
        for drift in (0.25, -0.25):
            with self.subTest(drift=drift):
                model = GeometricBrownianMotion(100, drift=drift, volatility=0)
                for dt in (0.5, 1.0, 2.0):
                    self.assertAlmostEqual(model.step(dt), 100 * math.exp(drift * model.get_time()))
        self.assertLess(GeometricBrownianMotion(0.5, drift=-1, volatility=0).step(), 0.5)

    def test_gbm_seeded_exact_transition_stays_positive(self):
        drift, volatility, dt = 0.02, 0.1, 0.25
        model = GeometricBrownianMotion(100, drift=drift, volatility=volatility, seed=7)
        reference_rng = random.Random(7)
        expected = 100.0
        for _ in range(2000):
            z = reference_rng.gauss(0.0, 1.0)
            expected *= math.exp((drift - volatility**2 / 2) * dt + volatility * math.sqrt(dt) * z)
            actual = model.step(dt)
            self.assertGreater(actual, 0.0)
            self.assertTrue(math.isfinite(actual))
            self.assertTrue(math.isclose(actual, expected, rel_tol=1e-12))

    def test_mean_reversion_from_either_side(self):
        for initial_value in (80, 100, 120):
            with self.subTest(initial_value=initial_value):
                model = MeanReverting(initial_value, 100, reversion_speed=0.5, volatility=0)
                for step in range(1, 6):
                    expected = 100 + (initial_value - 100) * 0.5**step
                    self.assertEqual(model.step(), expected)
                self.assertEqual(model.step(2), 100.0)
        extreme = MeanReverting(1e308, 2, reversion_speed=0.5, volatility=0)
        self.assertEqual(extreme.step(2), 2.0)

    def test_mean_reversion_seeded_transition_and_floor(self):
        z = random.Random(5).gauss(0.0, 1.0)
        model = MeanReverting(6, 10, reversion_speed=0.4, volatility=2, seed=5)
        dt = 0.5
        expected = 6 + 0.4 * (10 - 6) * dt + 2 * math.sqrt(dt) * z
        self.assertAlmostEqual(model.step(dt), expected)
        floored = MeanReverting(2, 2, volatility=2, min_value=1.5, seed=5)
        self.assertEqual(floored.step(), 1.5)

    def test_mean_reversion_rejects_invalid_reversion_step(self):
        model = MeanReverting(80, 100, reversion_speed=0.5, volatility=0)
        self.assert_unchanged(model, ValueError, "reversion_speed", 2.01)
        self.assertEqual(model.step(2), 100.0)
        slow_model = MeanReverting(100, 100, reversion_speed=1e-300)
        self.assert_unchanged(slow_model, ValueError, "reversion_speed", 1e-300)

    def test_invalid_common_parameters(self):
        nonfinite = (math.nan, math.inf, -math.inf, 10**400)
        for model_class, options in MODELS:
            for value in (0, -1, *nonfinite):
                with self.subTest(model=model_class.__name__, initial_value=value):
                    with self.assertRaisesRegex(ValueError, "initial_value"):
                        model_class(value, **options)
            for value in (-1, *nonfinite):
                with self.subTest(model=model_class.__name__, volatility=value):
                    with self.assertRaisesRegex(ValueError, "volatility"):
                        model_class(100, volatility=value, **options)
            for seed in (math.nan, math.inf, -math.inf, [], object(), (1,)):
                with self.subTest(model=model_class.__name__, seed=seed):
                    with self.assertRaisesRegex(ValueError, "seed"):
                        model_class(100, seed=seed, **options)

    def test_invalid_model_specific_parameters(self):
        nonfinite = (math.nan, math.inf, -math.inf)
        for model_class in (RandomWalk, GeometricBrownianMotion):
            for value in nonfinite:
                with self.subTest(model=model_class.__name__, drift=value):
                    with self.assertRaisesRegex(ValueError, "drift"):
                        model_class(100, drift=value)
        for model_class, options in (MODELS[0], MODELS[2]):
            for value in (0, -1, 101, *nonfinite):
                with self.subTest(model=model_class.__name__, min_value=value):
                    with self.assertRaisesRegex(ValueError, "min_value"):
                        model_class(100, min_value=value, **options)
        for parameter, values in (
            ("long_term_mean", (0, -1, 0.5, *nonfinite)),
            ("reversion_speed", (0, -1, *nonfinite)),
        ):
            for value in values:
                with self.subTest(parameter=parameter, value=value):
                    options = {"long_term_mean": 100, parameter: value}
                    with self.assertRaisesRegex(ValueError, parameter):
                        MeanReverting(100, **options)

    def test_invalid_time_increments_leave_models_unchanged(self):
        for model_class, options in MODELS:
            model = model_class(100, seed=11, **options)
            model.step(0.5)
            for dt in (0, -1, math.nan, math.inf, -math.inf, 10**400):
                with self.subTest(model=model_class.__name__, dt=dt):
                    self.assert_unchanged(model, ValueError, "dt", dt)

    def test_time_overflow_leaves_models_unchanged(self):
        models = (
            RandomWalk(100, volatility=0),
            GeometricBrownianMotion(100, volatility=0),
            MeanReverting(100, 100, reversion_speed=5e-309, volatility=0),
        )
        for model in models:
            with self.subTest(model=type(model).__name__):
                self.assertEqual(model.step(1e308), 100.0)
                self.assert_unchanged(model, OverflowError, "time", 1e308)

    def test_value_overflows_are_not_hidden_by_floor(self):
        max_value = sys.float_info.max
        cases = (
            RandomWalk(max_value, drift=max_value, volatility=0),
            RandomWalk(100, volatility=max_value, seed=5),
            MeanReverting(100, 100, volatility=max_value, seed=5),
            GeometricBrownianMotion(100, drift=1000, volatility=0),
            GeometricBrownianMotion(max_value, drift=1, volatility=0),
            GeometricBrownianMotion(100, volatility=max_value, seed=5),
        )
        for model in cases:
            with self.subTest(model=type(model).__name__, initial_value=model.get_value()):
                self.assert_unchanged(model, OverflowError, None, 1)

    def test_gbm_detects_underflow_to_zero(self):
        for initial_value, drift in ((100.0, -1000.0), (1e-320, -100.0)):
            model = GeometricBrownianMotion(initial_value, drift=drift, volatility=0)
            with self.subTest(initial_value=initial_value, drift=drift):
                self.assert_unchanged(model, FloatingPointError, "underflow", 1)
        model = GeometricBrownianMotion(1, drift=-740, volatility=0)
        self.assertGreater(model.step(), 0.0)

    def assert_unchanged(self, model, exception_type, message, dt):
        previous = (model.get_value(), model.get_time())
        if message is None:
            with self.assertRaises(exception_type):
                model.step(dt)
        else:
            with self.assertRaisesRegex(exception_type, message):
                model.step(dt)
        self.assertEqual((model.get_value(), model.get_time()), previous)


if __name__ == "__main__":
    unittest.main()
