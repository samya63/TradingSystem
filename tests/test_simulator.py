import math
import random
import unittest
from collections import Counter
from dataclasses import FrozenInstanceError
from unittest.mock import Mock, patch

import trading_core as tc
from agents import Agent, InformedTrader, LiquidityProvider, NoiseTrader
from simulator import MarketSimulator, RandomWalk, SimulationEvent, SimulatorConfig, SimulatorState, TraderInfo


def make_fundamental(seed):
    return RandomWalk(120, seed=seed)


class CustomAgent(Agent):
    def __init__(self, trader_id, gateway, *, label, seed=None):
        super().__init__(trader_id, gateway, seed)
        self.label = label
        self.seed = seed

    def on_step(self, timestamp):
        raise AssertionError("Task 39.1 must never schedule an agent")


class SimulatorSetupTests(unittest.TestCase):
    def setUp(self):
        self.sim = MarketSimulator(SimulatorConfig(seed=42), make_fundamental)

    def test_initial_state_and_read_only_properties(self):
        self.assertIs(self.sim.state, SimulatorState.SETUP)
        self.assertEqual(self.sim.time, 0.0)
        self.assertEqual(self.sim.event_count, 0)
        self.assertEqual(self.sim.trader_ids, ())
        self.assertEqual(self.sim.agent_count, 0)
        self.assertEqual(self.sim.fundamental_value, 120)
        for name in ("state", "time", "event_count", "trader_ids", "agent_count",
                     "fundamental_value"):
            with self.subTest(name=name), self.assertRaises(AttributeError):
                setattr(self.sim, name, None)

    def test_exchange_uses_configured_reference_price_and_copies_risk_limits(self):
        limits = tc.RiskLimits()
        limits.max_order_quantity = 2
        config = SimulatorConfig(initial_reference_price=200, risk_limits=limits, time_step=0.25)
        sim = MarketSimulator(config, make_fundamental)
        limits.max_order_quantity = 10
        agent = sim.add_agent(1, NoiseTrader, 10_000)
        rejected = agent.submit_limit_order(tc.Side.BUY, 200, 3, 0)
        self.assertEqual(rejected.risk_reject_reason, tc.RiskRejectReason.ORDER_QUANTITY_LIMIT)
        self.assertEqual(agent.submit_limit_order(tc.Side.BUY, 200, 2, 0).status,
                         tc.OrderStatus.RESTING)
        self.assertEqual(config.time_step, 0.25)
        self.assertIsNot(SimulatorConfig().risk_limits, SimulatorConfig().risk_limits)

    def test_config_rejects_invalid_values_and_types(self):
        for field, values in {
            "initial_reference_price": (0, -1, 2**63),
            "time_step": (0, -1, float("inf"), float("nan"), 10**400),
        }.items():
            for value in values:
                with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                    SimulatorConfig(**{field: value})
        for field, values in {
            "initial_reference_price": (True, "100", 100.0),
            "time_step": (True, "1", None),
            "seed": (True, 1.0, None),
            "risk_limits": (None, {}),
        }.items():
            for value in values:
                with self.subTest(field=field, value=value), self.assertRaises(TypeError):
                    SimulatorConfig(**{field: value})

        limits = tc.RiskLimits()
        limits.max_order_quantity = 0
        with self.assertRaisesRegex(ValueError, "risk limits"):
            MarketSimulator(SimulatorConfig(risk_limits=limits), make_fundamental)

    def test_rejects_invalid_fundamental_factory_or_model(self):
        with self.assertRaises(TypeError):
            MarketSimulator(None, make_fundamental)
        with self.assertRaises(TypeError):
            MarketSimulator(SimulatorConfig(), RandomWalk(120))
        with self.assertRaises(TypeError):
            MarketSimulator(SimulatorConfig(), lambda seed: object())
        advanced = RandomWalk(120)
        advanced.step()
        with self.assertRaisesRegex(ValueError, "time zero"):
            MarketSimulator(SimulatorConfig(), lambda seed: advanced)

    def test_registers_baselines_and_custom_factory(self):
        for trader_id, agent_class, kwargs in (
            (9, NoiseTrader, {"reference_price": 101}),
            (3, InformedTrader, {"signal_noise": 0.5}),
            (11, LiquidityProvider, {"half_spread": 1}),
        ):
            agent = self.sim.add_agent(trader_id, agent_class, 10_000, agent_kwargs=kwargs)
            self.assertIsInstance(agent, agent_class)
            self.assertEqual(agent.get_trader_id(), trader_id)
            self.assertEqual(agent.get_portfolio().initial_cash, 10_000)

        received = []

        def factory(trader_id, gateway, *, seed, **kwargs):
            received.append((trader_id, gateway, seed, kwargs))
            return CustomAgent(trader_id, gateway, seed=seed, **kwargs)

        custom = self.sim.add_agent(0, factory, 0, agent_kwargs={"label": "custom"},
                                    seed="explicit", activation_weight=2.5)
        trader_id, gateway, seed, kwargs = received[0]
        self.assertIsInstance(gateway, tc.TradingGateway)
        self.assertEqual((trader_id, seed, kwargs), (0, "explicit", {"label": "custom"}))
        self.assertEqual(custom.label, "custom")
        self.assertEqual(self.sim._registrations[0].activation_weight, 2.5)
        self.assertEqual(self.sim.trader_ids, (9, 3, 11, 0))
        self.assertEqual(self.sim.agent_count, 4)

    def test_gateways_scope_orders_and_portfolios_to_registered_traders(self):
        first = self.sim.add_agent(3, NoiseTrader, 10_000)
        second = self.sim.add_agent(2**64 - 1, NoiseTrader, 20_000)
        report = first.submit_limit_order(tc.Side.BUY, 99, 1, 0)
        self.assertEqual(report.status, tc.OrderStatus.RESTING)
        self.assertEqual(first.get_order(report.order_id).order.trader_id, 3)
        self.assertIsNone(second.get_order(report.order_id))
        self.assertFalse(second.cancel_order(report.order_id).success)
        self.assertEqual(second.get_portfolio().cash, 20_000)

    def test_invalid_registration_leaves_setup_usable(self):
        for trader_id in (True, "1", -1, 2**64):
            with self.subTest(trader_id=trader_id), self.assertRaises((TypeError, ValueError)):
                self.sim.add_agent(trader_id, NoiseTrader, 1)
        for cash in (True, "1", 1.2, -1, 2**63):
            with self.subTest(cash=cash), self.assertRaises((TypeError, ValueError)):
                self.sim.add_agent(1, NoiseTrader, cash)
        for weight in (False, "1", 0, -1, float("inf"), float("nan"), 10**400):
            with self.subTest(weight=weight), self.assertRaises((TypeError, ValueError)):
                self.sim.add_agent(1, NoiseTrader, 1, activation_weight=weight)
        for kwargs in ({"agent_kwargs": []}, {"agent_kwargs": {1: 2}},
                       {"agent_kwargs": {"gateway": object()}}, {"seed": True},
                       {"seed": object()}, {"seed": (1,)}, {"seed": float("nan")}):
            with self.subTest(kwargs=kwargs), self.assertRaises((TypeError, ValueError)):
                self.sim.add_agent(1, NoiseTrader, 1, **kwargs)
        with self.assertRaises(TypeError):
            self.sim.add_agent(1, None, 1)
        self.assertEqual(self.sim._exchange.trader_count(), 0)
        self.sim.add_agent(1, NoiseTrader, 1)
        with self.assertRaisesRegex(ValueError, "already registered"):
            self.sim.add_agent(1, NoiseTrader, 1)
        self.assertEqual(self.sim.trader_ids, (1,))
        self.assertEqual(self.sim._exchange.trader_count(), 1)
        self.assertIs(self.sim.state, SimulatorState.SETUP)

    def test_constructor_failure_after_native_registration_is_terminal(self):
        self.sim.add_agent(1, NoiseTrader, 1)

        def fail(trader_id, gateway, *, seed):
            raise LookupError("constructor failure")

        with self.assertRaisesRegex(LookupError, "constructor failure"):
            self.sim.add_agent(2, fail, 1)
        self.assertTrue(self.sim._exchange.has_trader(2))
        self.assertEqual(self.sim.trader_ids, (1,))
        self.assertIs(self.sim.state, SimulatorState.FAILED)
        with self.assertRaises(RuntimeError):
            self.sim.start()
        with self.assertRaises(RuntimeError):
            self.sim.add_agent(3, NoiseTrader, 1)

    def test_factory_must_preserve_agent_identity_and_gateway(self):
        wrong_gateway = self.sim.add_agent(9, NoiseTrader, 1)._gateway
        factories = (
            (lambda trader_id, gateway, seed: object(), TypeError),
            (lambda trader_id, gateway, seed: NoiseTrader(7, gateway, seed=seed), ValueError),
            (lambda trader_id, gateway, seed: NoiseTrader(trader_id, wrong_gateway, seed=seed),
             ValueError),
        )
        for factory, error in factories:
            with self.subTest(error=error):
                sim = MarketSimulator(SimulatorConfig(), make_fundamental)
                with self.assertRaises(error):
                    sim.add_agent(1, factory, 1)
                self.assertIs(sim.state, SimulatorState.FAILED)
                self.assertEqual(sim.trader_ids, ())

    def test_factory_cannot_start_or_register_reentrantly(self):
        def factory(trader_id, gateway, *, seed):
            with self.assertRaises(RuntimeError):
                self.sim.start()
            with self.assertRaises(RuntimeError):
                self.sim.add_agent(2, NoiseTrader, 1)
            return NoiseTrader(trader_id, gateway, seed=seed)

        self.sim.add_agent(1, factory, 1)
        self.assertEqual(self.sim.trader_ids, (1,))
        self.assertIs(self.sim.state, SimulatorState.SETUP)

    def test_start_seals_registration_without_advancing(self):
        self.sim.add_agent(1, CustomAgent, 0, agent_kwargs={"label": "no events"})
        self.sim.start()
        self.assertIs(self.sim.state, SimulatorState.RUNNING)
        self.assertEqual((self.sim.time, self.sim.event_count, self.sim.fundamental_value),
                         (0.0, 0, 120))
        with self.assertRaises(RuntimeError):
            self.sim.add_agent(2, NoiseTrader, 1)
        with self.assertRaises(RuntimeError):
            self.sim.start()

    def test_seed_derivation_is_stable_per_stream_and_trader(self):
        options = {"label": "derived"}
        first = self.sim.add_agent(15, CustomAgent, 1, agent_kwargs=options)
        second_sim = MarketSimulator(SimulatorConfig(seed=42), make_fundamental)
        other = second_sim.add_agent(6, CustomAgent, 1, agent_kwargs=options)
        replay = second_sim.add_agent(15, CustomAgent, 1, agent_kwargs=options)
        self.assertEqual(first.seed, replay.seed)
        self.assertNotEqual(first.seed, other.seed)
        self.assertNotEqual(first.seed, self.sim._derive_seed("signal", 15))
        self.assertEqual(self.sim._derive_seed("fundamental"),
                         second_sim._derive_seed("fundamental"))
        different = MarketSimulator(SimulatorConfig(seed=43), make_fundamental)
        self.assertNotEqual(first.seed, different.add_agent(
            15, CustomAgent, 1, agent_kwargs=options).seed)

    def test_rng_streams_are_independent_and_reproducible(self):
        global_state = random.getstate()
        first_agent = self.sim.add_agent(1, NoiseTrader, 1)
        self.sim.add_agent(2, NoiseTrader, 1)
        replay = MarketSimulator(SimulatorConfig(seed=42), make_fundamental)
        replay_agent = replay.add_agent(1, NoiseTrader, 1)
        replay.add_agent(2, NoiseTrader, 1)
        self.sim._scheduler_rng.random()
        self.sim._registrations[2].signal_rng.random()
        self.assertEqual(self.sim._registrations[1].signal_rng.gauss(0, 2),
                         replay._registrations[1].signal_rng.gauss(0, 2))
        self.assertEqual(first_agent._rng.random(), replay_agent._rng.random())
        self.assertEqual(self.sim._fundamental.step(), replay._fundamental.step())
        expected = random.Random(self.sim._derive_seed("scheduler"))
        expected.random()
        self.assertEqual(self.sim._scheduler_rng.random(), expected.random())
        self.assertEqual(random.getstate(), global_state)


class RecordingAgent(Agent):
    def __init__(self, trader_id, gateway, *, seed=None):
        super().__init__(trader_id, gateway, seed)
        self.activations = []

    def on_step(self, timestamp):
        self.activations.append(timestamp)


class RecordingInformedTrader(InformedTrader):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.calls = []

    def receive_signal(self, signal, timestamp):
        self.calls.append(("signal", timestamp, signal))
        super().receive_signal(signal, timestamp)

    def on_step(self, timestamp):
        self.calls.append(("step", timestamp))
        super().on_step(timestamp)


class SimulatorExecutionTests(unittest.TestCase):
    def simulator(self, *, seed=42, time_step=0.25, factory=None, **kwargs):
        if factory is None:
            def factory(model_seed):
                return RandomWalk(120, drift=2, volatility=0, seed=model_seed)
        return MarketSimulator(SimulatorConfig(seed=seed, time_step=time_step, **kwargs), factory)

    def test_each_step_activates_one_agent_and_advances_clock_and_model(self):
        sim = self.simulator(time_step=0.1)
        agents = {trader_id: sim.add_agent(trader_id, RecordingAgent, 0)
                  for trader_id in (8, 2, 15)}
        reference = RandomWalk(120, drift=2, volatility=0)
        sim.start()
        self.assertEqual((sim.timestamp, sim.time, sim.event_count), (0, 0.0, 0))
        expected_calls = {trader_id: [] for trader_id in agents}
        for index in range(1, 31):
            event = sim.step()
            expected_calls[event.trader_id].append(index)
            self.assertEqual(event, SimulationEvent(
                index, index, index * 0.1, event.trader_id, "RecordingAgent", reference.step(0.1)
            ))
            self.assertEqual((sim.timestamp, sim.time, sim.event_count, sim.fundamental_value),
                             (index, index * 0.1, index, event.fundamental_value))
        self.assertEqual({key: agent.activations for key, agent in agents.items()}, expected_calls)
        with self.assertRaises(FrozenInstanceError):
            event.timestamp = 0
        with self.assertRaises(AttributeError):
            sim.timestamp = 0

    def test_seed_and_sorted_trader_ids_control_scheduling(self):
        def events(seed, trader_ids):
            sim = self.simulator(seed=seed, factory=make_fundamental)
            for trader_id in trader_ids:
                sim.add_agent(trader_id, RecordingAgent, 0, activation_weight=trader_id)
            sim.start()
            return [sim.step() for _ in range(100)]

        baseline = events(123, (1, 2, 3))
        self.assertEqual(baseline, events(123, (3, 1, 2)))
        self.assertNotEqual([event.trader_id for event in baseline],
                            [event.trader_id for event in events(124, (1, 2, 3))])

    def test_weighted_activation_frequencies_for_fixed_seed(self):
        sim = self.simulator()
        for trader_id, weight in ((1, 0.5), (2, 1), (3, 3.5)):
            sim.add_agent(trader_id, RecordingAgent, 0, activation_weight=weight)
        sim.start()
        sample_count = 8_000
        counts = Counter(sim.step().trader_id for _ in range(sample_count))
        for trader_id, expected in ((1, 0.1), (2, 0.2), (3, 0.7)):
            self.assertAlmostEqual(counts[trader_id] / sample_count, expected, delta=0.025)

    def test_weight_scaling_handles_extreme_finite_weights(self):
        sim = self.simulator()
        for trader_id, weight in ((1, 1e308), (2, 1e308), (3, 5e-324)):
            sim.add_agent(trader_id, RecordingAgent, 0, activation_weight=weight)
        sim.start()
        first, second, total = sim._cumulative_weights
        self.assertEqual(second, 2 * first)
        self.assertEqual(total - second, 1)
        with patch.object(sim._scheduler_rng, "randrange", return_value=total - 1):
            self.assertEqual(sim.step().trader_id, 3)

    def test_zero_noise_signal_is_exact_and_delivered_before_activation(self):
        sim = self.simulator()
        agent = sim.add_agent(1, RecordingInformedTrader, 0, agent_kwargs={"signal_noise": 0})
        rng = sim._registrations[1].signal_rng
        original_rng_state = rng.getstate()
        sim.start()
        for timestamp in (1, 2):
            event = sim.step()
            self.assertEqual(agent.calls[-2:], [
                ("signal", timestamp, event.fundamental_value), ("step", timestamp),
            ])
            self.assertIsNone(agent._signal)
        self.assertEqual(rng.getstate(), original_rng_state)

    def test_noisy_signals_replay_with_independent_per_trader_draws(self):
        def run():
            sim = self.simulator()
            agents = {key: sim.add_agent(key, RecordingInformedTrader, 0,
                                        agent_kwargs={"signal_noise": 2}) for key in (1, 2)}
            expected_rngs = {key: random.Random(sim._derive_seed("signal", key)) for key in agents}
            sim.start()
            events = []
            for _ in range(30):
                event = sim.step()
                key = event.trader_id
                expected = event.fundamental_value + 2 * expected_rngs[key].gauss(0.0, 1.0)
                self.assertEqual(agents[key].calls[-2:], [
                    ("signal", event.timestamp, expected), ("step", event.timestamp),
                ])
                events.append(event)
            for key, expected in expected_rngs.items():
                self.assertTrue(agents[key].calls)
                self.assertEqual(sim._registrations[key].signal_rng.getstate(), expected.getstate())
            return events, [agent.calls for agent in agents.values()]

        self.assertEqual(run(), run())

    def test_public_agents_do_not_receive_privileged_signals(self):
        for agent_class in (RecordingAgent, NoiseTrader, LiquidityProvider):
            with self.subTest(agent_class=agent_class):
                sim = self.simulator()
                agent = sim.add_agent(1, agent_class, 10_000)
                rng = sim._registrations[1].signal_rng
                initial = rng.getstate()
                sim.start()
                self.assertEqual(sim.step().agent_type, agent_class.__name__)
                self.assertFalse(hasattr(agent, "receive_signal"))
                self.assertEqual(rng.getstate(), initial)

    def test_liquidity_provider_refreshes_in_one_event_without_forced_trade(self):
        sim = self.simulator()
        agent = sim.add_agent(1, LiquidityProvider, 10_000)
        sim.start()
        before = agent.get_market_snapshot(sim.timestamp)
        self.assertEqual((before.best_bid, before.best_ask, before.last_trade_price),
                         (None, None, None))
        first = sim.step()
        orders = agent.get_active_orders()
        self.assertEqual({(item.order.side, item.order.price, item.order.timestamp)
                          for item in orders},
                         {(tc.Side.BUY, 98, first.timestamp), (tc.Side.SELL, 102, first.timestamp)})
        second = sim.step()
        replacements = agent.get_active_orders()
        self.assertEqual(len(replacements), 2)
        self.assertEqual({item.order.timestamp for item in replacements}, {second.timestamp})
        for item in orders:
            self.assertEqual(agent.get_order(item.order.id).order.status, tc.OrderStatus.CANCELLED)
        after = agent.get_market_snapshot(second.timestamp)
        self.assertIsNone(after.last_trade_price)
        self.assertNotEqual(after.mid_price, second.fundamental_value)
        self.assertEqual(sim.event_count, 2)

    def test_informed_activation_trades_at_resting_ask_not_fundamental(self):
        sim = self.simulator()
        seller = sim.add_agent(1, RecordingAgent, 0)
        buyer = sim.add_agent(2, InformedTrader, 10_000, agent_kwargs={
            "signal_noise": 0, "min_quantity": 1, "max_quantity": 1,
        })
        offer = seller.submit_limit_order(tc.Side.SELL, 103, 1, 0)
        self.assertEqual(offer.status, tc.OrderStatus.RESTING)
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange", return_value=1):
            event = sim.step()
        self.assertEqual(event.trader_id, 2)
        self.assertEqual(seller.activations, [])
        self.assertEqual(seller.get_order(offer.order_id).order.status, tc.OrderStatus.FILLED)
        market = buyer.get_market_snapshot(event.timestamp)
        self.assertEqual(market.last_trade_price, 103)
        self.assertNotEqual(market.last_trade_price, event.fundamental_value)
        self.assertEqual((buyer.get_portfolio().position, buyer.get_portfolio().cash), (1, 9_897))

    def test_order_rejection_is_a_completed_event(self):
        limits = tc.RiskLimits()
        limits.max_order_quantity = 1
        sim = self.simulator(risk_limits=limits)
        agent = sim.add_agent(1, LiquidityProvider, 10_000)
        reports = []

        def submit(*args):
            report = agent._gateway.submit_limit_order(*args)
            reports.append(report)
            return report

        sim.start()
        with patch.object(agent, "submit_limit_order", side_effect=submit):
            event = sim.step()
        self.assertEqual(len(reports), 2)
        self.assertTrue(all(not report.accepted for report in reports))
        self.assertEqual((event.event_index, sim.state), (1, SimulatorState.RUNNING))
        self.assertEqual(agent.get_active_orders(), [])

    def test_agent_exception_after_submission_preserves_mutations_and_fails(self):
        sim = self.simulator()
        agent = sim.add_agent(1, RecordingAgent, 10_000)

        def fail(timestamp):
            report = agent.submit_limit_order(tc.Side.BUY, 99, 1, timestamp)
            self.assertTrue(report.accepted)
            raise LookupError("agent failed")

        sim.start()
        with patch.object(agent, "on_step", side_effect=fail):
            with self.assertRaisesRegex(LookupError, "agent failed"):
                sim.step()
        self.assertIs(sim.state, SimulatorState.FAILED)
        self.assertEqual((sim.timestamp, sim.time, sim.event_count), (1, 0.25, 0))
        self.assertEqual(agent.get_active_orders()[0].order.timestamp, 1)
        with self.assertRaises(RuntimeError):
            sim.step()

    def test_fundamental_failure_does_not_activate_agent(self):
        class FailingModel(RandomWalk):
            def step(self, dt=1.0):
                raise ArithmeticError("model failed")

        sim = self.simulator(factory=lambda seed: FailingModel(120, seed=seed))
        agent = sim.add_agent(1, RecordingAgent, 0)
        rng_state = sim._scheduler_rng.getstate()
        sim.start()
        with self.assertRaisesRegex(ArithmeticError, "model failed"):
            sim.step()
        self.assertEqual(agent.activations, [])
        self.assertEqual(sim._scheduler_rng.getstate(), rng_state)
        self.assertEqual((sim.event_count, sim.state), (0, SimulatorState.FAILED))

    def test_unexpected_gateway_exception_is_terminal(self):
        sim = self.simulator()
        agent = sim.add_agent(1, LiquidityProvider, 10_000)
        sim.start()
        with patch.object(agent, "get_market_snapshot", side_effect=RuntimeError("gateway failed")):
            with self.assertRaisesRegex(RuntimeError, "gateway failed"):
                sim.step()
        self.assertEqual((sim.event_count, sim.state), (0, SimulatorState.FAILED))

    def test_timestamp_overflow_is_rejected_before_mutating_clock_or_model(self):
        sim = self.simulator()
        agent = sim.add_agent(1, RecordingAgent, 0)
        sim.start()
        sim._timestamp = 2**64 - 1
        with self.assertRaisesRegex(OverflowError, "timestamp"):
            sim.step()
        self.assertEqual((sim.timestamp, sim.time, sim.event_count, sim.fundamental_value),
                         (2**64 - 1, 0.0, 0, 120))
        self.assertEqual(agent.activations, [])
        self.assertIs(sim.state, SimulatorState.FAILED)

    def test_elapsed_time_overflow_blocked_before_next_event(self):
        sim = self.simulator(time_step=1e308, factory=lambda seed: RandomWalk(120, seed=seed,
                                                                            volatility=0))
        agent = sim.add_agent(1, RecordingAgent, 0)
        sim.start()
        sim.step()
        with self.assertRaisesRegex(OverflowError, "elapsed time"):
            sim.step()
        self.assertEqual(agent.activations, [1])
        self.assertEqual((sim.timestamp, sim.time, sim.event_count, sim.state),
                         (1, 1e308, 1, SimulatorState.FAILED))

    def test_lifecycle_and_reentrant_step(self):
        sim = self.simulator()
        with self.assertRaises(RuntimeError):
            sim.step()
        with self.assertRaisesRegex(RuntimeError, "without registered agents"):
            sim.start()
        self.assertIs(sim.state, SimulatorState.SETUP)
        agent = sim.add_agent(1, RecordingAgent, 0)
        sim.start()
        with self.assertRaises(RuntimeError):
            sim.add_agent(2, RecordingAgent, 0)

        def activate(timestamp):
            self.assertEqual((timestamp, sim.timestamp, sim.event_count), (1, 1, 0))
            with self.assertRaisesRegex(RuntimeError, "outside an activation"):
                sim.step()

        with patch.object(agent, "on_step", side_effect=activate) as step:
            sim.step()
        step.assert_called_once_with(1)
        self.assertEqual((sim.event_count, sim.state), (1, SimulatorState.RUNNING))


class SimulatorResearchTests(unittest.TestCase):
    def make_simulator(self):
        sim = MarketSimulator(SimulatorConfig(seed=42, time_step=0.125), make_fundamental)
        for trader_id, agent_class in enumerate(
            (RecordingAgent, NoiseTrader, NoiseTrader, InformedTrader, LiquidityProvider), 1
        ):
            sim.add_agent(trader_id, agent_class, 100_000)
        return sim

    def snapshot(self, simulator):
        market = simulator.get_market_snapshot()
        traders = []
        for trader_id in simulator.trader_ids:
            portfolio = simulator.get_portfolio(trader_id)
            exposure = simulator.get_exposure(trader_id)
            orders = simulator.get_active_orders(trader_id)
            traders.append((
                portfolio.cash, portfolio.position, portfolio.realized_pnl,
                portfolio.average_entry_price, exposure.outstanding_buy_quantity,
                exposure.outstanding_sell_quantity, exposure.reserved_cash,
                tuple((item.order.id, item.order.price, item.order.remaining_quantity,
                       item.order.side, item.order.timestamp) for item in orders),
            ))
        return (
            simulator.event_count, simulator.time, simulator.fundamental_value,
            market.best_bid, market.best_ask, market.last_trade_price,
            [(level.price, level.quantity) for level in market.bids],
            [(level.price, level.quantity) for level in market.asks],
            traders,
        )

    def test_run_validation_and_zero_preserve_state(self):
        sim = self.make_simulator()
        self.assertIsNone(sim.run(0))
        self.assertIs(sim.state, SimulatorState.SETUP)
        with self.assertRaises(RuntimeError):
            sim.run(1)
        sim.start()
        baseline = self.snapshot(sim)
        before = sim._scheduler_rng.getstate()
        callback = Mock()
        sim.set_event_sink(callback)
        for invalid in (True, False, 2.0, "1", None, float("nan"), float("inf")):
            with self.subTest(invalid=invalid), self.assertRaises(TypeError):
                sim.run(invalid)
        with self.assertRaises(ValueError):
            sim.run(-1)
        sim.run(0)
        self.assertEqual(self.snapshot(sim), baseline)
        self.assertEqual(sim._scheduler_rng.getstate(), before)
        callback.assert_not_called()

    def test_step_split_batch_and_fresh_reconstruction_match(self):
        split = self.make_simulator()
        whole = self.make_simulator()
        stepped = self.make_simulator()
        histories = [[], [], []]
        for simulator, history in zip((split, whole, stepped), histories):
            simulator.set_event_sink(history.append)
            simulator.start()

        split.run(100)
        self.assertEqual(split.event_count, 100)
        split.run(200)
        self.assertIsNone(whole.run(300))
        self.assertEqual([stepped.step() for _ in range(300)], histories[2])
        self.assertEqual(histories[0], histories[1])
        self.assertEqual(histories[1], histories[2])
        self.assertEqual(self.snapshot(split), self.snapshot(whole))
        self.assertEqual(self.snapshot(whole), self.snapshot(stepped))
        self.assertEqual({event.agent_type for event in histories[0]},
                         {"RecordingAgent", "NoiseTrader", "InformedTrader", "LiquidityProvider"})

    def test_trusted_market_and_trader_inspection(self):
        sim = MarketSimulator(SimulatorConfig(), make_fundamental)
        with self.assertRaises(RuntimeError):
            sim.get_market_snapshot()
        self.assertEqual(sim.get_trader_info(), ())
        sim.add_agent(2, RecordingAgent, 1000, activation_weight=0.5)
        maker = sim.add_agent(1, LiquidityProvider, 10_000)
        info = sim.get_trader_info()
        self.assertEqual(info, (TraderInfo(2, "RecordingAgent", 0.5),
                                TraderInfo(1, "LiquidityProvider", 1.0)))
        with self.assertRaises(FrozenInstanceError):
            info[0].activation_weight = 2.0
        for lookup in (sim.get_portfolio, sim.get_exposure, sim.get_active_orders):
            with self.assertRaises(KeyError):
                lookup(3)
            with self.assertRaises(TypeError):
                lookup(True)
        for depth, error in ((-1, ValueError), (True, TypeError), (2**64, ValueError)):
            with self.subTest(depth=depth), self.assertRaises(error):
                sim.get_market_snapshot(depth)
        self.assertEqual(sim.get_market_snapshot().timestamp, 0)
        before = sim.get_exposure(1)
        maker.on_step(0)
        market = sim.get_market_snapshot(depth=1)
        self.assertEqual((market.best_bid, market.best_ask), (98, 102))
        rows = sim.get_active_orders(1)
        self.assertEqual([item.order.side for item in rows], [tc.Side.BUY, tc.Side.SELL])
        self.assertEqual(sim.get_active_orders(2), ())
        self.assertEqual(sim.get_portfolio(2).cash, 1000)
        self.assertEqual(before.active_order_count, 0)
        self.assertEqual(sim.get_exposure(1).active_order_count, 2)

    def test_read_only_recording_matches_headless_and_checks_book_after_every_event(self):
        observed = self.make_simulator()
        headless = self.make_simulator()
        counter = 0

        def record(event):
            nonlocal counter
            counter += 1
            self.assertEqual((event.event_index, event.timestamp),
                             (observed.event_count, observed.timestamp))
            market = observed.get_market_snapshot(depth=1)
            self.assertEqual(market.timestamp, event.timestamp)
            if market.best_bid is not None and market.best_ask is not None:
                self.assertLess(market.best_bid, market.best_ask)

        observed.set_event_sink(record)
        for simulator in (observed, headless):
            simulator.start()
            simulator.run(20_000)
        self.assertEqual(counter, 20_000)
        self.assertEqual(self.snapshot(observed), self.snapshot(headless))
        portfolios = [headless.get_portfolio(trader_id) for trader_id in headless.trader_ids]
        self.assertEqual(sum(item.position for item in portfolios), 0)
        self.assertEqual(sum(item.cash for item in portfolios),
                         sum(item.initial_cash for item in portfolios))
        mark = headless.fundamental_value
        self.assertAlmostEqual(math.fsum(
            item.cash - item.initial_cash + item.position * mark for item in portfolios
        ), 0.0, delta=1e-8)
        self.assertTrue(any(item.cash != item.initial_cash for item in portfolios))

    def test_sink_failure_stops_batch_after_commit_and_can_resume(self):
        sim = self.make_simulator()
        expected = self.make_simulator()
        attempted = []

        def broken(event):
            attempted.append(event.event_index)
            self.assertEqual(sim.event_count, event.event_index)
            with self.assertRaises(RuntimeError):
                sim.step()
            with self.assertRaises(RuntimeError):
                sim.set_event_sink(None)
            if event.event_index == 2:
                raise LookupError("storage failure")

        with self.assertRaises(TypeError):
            sim.set_event_sink(42)
        sim.set_event_sink(broken)
        sim.start()
        with self.assertRaisesRegex(LookupError, "storage failure"):
            sim.run(5)
        self.assertEqual(attempted, [1, 2])
        self.assertEqual((sim.state, sim.event_count), (SimulatorState.RUNNING, 2))
        sim.set_event_sink(None)
        sim.run(3)
        expected.start()
        expected.run(5)
        self.assertEqual(self.snapshot(sim), self.snapshot(expected))

    def test_agent_failure_never_notifies_sink(self):
        sim = self.make_simulator()
        sim.add_agent(10, CustomAgent, 0, agent_kwargs={"label": "fails on activation"})
        events = []
        sim.set_event_sink(events.append)
        sim.start()
        with patch.object(sim._scheduler_rng, "randrange",
                          return_value=sim._cumulative_weights[-1] - 1):
            with self.assertRaises(AssertionError):
                sim.run(3)
        self.assertEqual(events, [])
        self.assertEqual(sim.event_count, 0)
        self.assertIs(sim.state, SimulatorState.FAILED)


if __name__ == "__main__":
    unittest.main()
