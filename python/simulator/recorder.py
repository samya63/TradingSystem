"""Optional exact request capture, sampled observations, and filtered exports."""

from __future__ import annotations

import csv
import json
from collections.abc import Iterable, Iterator, Mapping
from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from .simulator import MarketSimulator, SimulationEvent, SimulatorState, _bounded_integer


def _columns(fields: str) -> tuple[str, ...]:
    return tuple(fields.split())


_SCHEMAS = {
    "market": _columns(
        "event_index timestamp time best_bid best_ask midpoint spread last_trade_price "
        "best_bid_quantity best_ask_quantity bid_depth_quantity ask_depth_quantity imbalance"
    ),
    "trades": _columns(
        "trade_id event_index request_index phase timestamp sequence price quantity buyer_id "
        "seller_id buy_order_id sell_order_id aggressor_side"
    ),
    "orders": _columns(
        "event_index request_index phase timestamp trader_id order_id action side order_type "
        "requested_price requested_quantity success filled_quantity remaining_quantity "
        "cancelled_quantity status exchange_reject_reason risk_reject_reason "
        "best_bid_before best_ask_before midpoint_before"
    ),
    "portfolios": _columns(
        "event_index timestamp trader_id initial_cash cash position average_entry_price realized_pnl "
        "unrealized_pnl total_pnl equity mark_price reserved_cash outstanding_buy_quantity "
        "outstanding_sell_quantity active_order_count"
    ),
    "orderbook": _columns("event_index timestamp side price quantity"),
    "activations": _columns("event_index timestamp time trader_id agent_type"),
    "diagnostics": _columns("event_index timestamp trader_id observation_index name value"),
    "private_signals": _columns("event_index timestamp trader_id signal"),
    "fundamental": _columns("event_index timestamp time fundamental_value"),
}
_PUBLIC_TRADES = _columns("trade_id event_index timestamp price quantity aggressor_side")
_OWN_EXECUTIONS = _PUBLIC_TRADES + ("buy_order_id", "sell_order_id")
_TRADER_DATASETS = {"orders", "portfolios", "activations", "diagnostics", "private_signals"}
_RISK_FIELDS = _columns(
    "max_order_quantity max_long_position max_short_position max_order_notional "
    "max_price_deviation enforce_cash_limit"
)
_MARK_POLICY = "Public midpoint, then last trade price. Otherwise unavailable."


@dataclass(frozen=True)
class RecorderConfig:
    """Select exact datasets independently of post-event snapshot cadence."""

    enabled: bool = True
    datasets: frozenset[str] = frozenset(_SCHEMAS)
    market_interval: int = 10
    portfolio_interval: int = 100
    orderbook_interval: int = 100
    depth: int = 5
    portfolio_trader_ids: tuple[int, ...] | None = None

    def __post_init__(self) -> None:
        if not isinstance(self.enabled, bool):
            raise TypeError("enabled must be a boolean")
        if not isinstance(self.datasets, (set, frozenset, list, tuple)):
            raise TypeError("datasets must be a collection of dataset names")
        datasets = frozenset(self.datasets)
        if not datasets <= _SCHEMAS.keys():
            raise ValueError("unknown recorder dataset")
        object.__setattr__(self, "datasets", datasets)
        for name in ("market_interval", "portfolio_interval", "orderbook_interval", "depth"):
            _bounded_integer(getattr(self, name), name, 1, 2**64 - 1)
        if self.portfolio_trader_ids is not None:
            if not isinstance(self.portfolio_trader_ids, (tuple, list)):
                raise TypeError("portfolio_trader_ids must be a tuple or list")
            for trader_id in self.portfolio_trader_ids:
                _bounded_integer(trader_id, "portfolio trader ID", 0, 2**64 - 1)
            object.__setattr__(self, "portfolio_trader_ids",
                               tuple(sorted(set(self.portfolio_trader_ids))))


class MarketRecorder:
    """Single-run in-memory recorder for trusted research callers."""

    def __init__(
        self, config: RecorderConfig | None = None, *, metadata: Mapping[str, Any] | None = None
    ) -> None:
        if config is not None and not isinstance(config, RecorderConfig):
            raise TypeError("config must be a RecorderConfig")
        if metadata is not None and not isinstance(metadata, Mapping):
            raise TypeError("metadata must be a mapping")
        self._config = config if config is not None else RecorderConfig()
        self._metadata = json.loads(json.dumps(dict(metadata or {}), allow_nan=False))
        self._rows: dict[str, list[dict[str, Any]]] = {
            name: [] for name in _SCHEMAS if self._config.enabled and name in self._config.datasets
        }
        self._simulator: MarketSimulator | None = None
        self._experiment: dict[str, Any] | None = None
        self._trader_ids: tuple[int, ...] = ()
        self._completed_events = 0
        self._failed_event: int | None = None
        self._error: str | None = None
        self._request_event = -1
        self._request_index = 0
        self._snapshot_tail: dict[str, tuple[int, int]] = {}

    def _wants(self, name: str) -> bool:
        return name in self._rows

    def attach(self, simulator: MarketSimulator) -> None:
        """Attach once, before start. Attach before any setup orders to capture them."""
        if not isinstance(simulator, MarketSimulator):
            raise TypeError("simulator must be a MarketSimulator")
        if self._experiment is not None or simulator._recorder is not None:
            raise RuntimeError("a recorder is single-use and a simulator accepts one recorder")
        if simulator.state is not SimulatorState.SETUP or simulator._registering:
            raise RuntimeError("attach requires simulator setup outside registration")
        config = simulator._config
        limits = simulator._exchange.get_risk_limits()
        if "orders" in self._rows or "trades" in self._rows:
            simulator._exchange.set_request_recording(True)
        self._experiment = dict(seed=config.seed, time_step=config.time_step,
                                initial_reference_price=config.initial_reference_price,
                                risk_limits={name: getattr(limits, name) for name in _RISK_FIELDS},
                                fundamental_model=type(simulator._fundamental).__name__,
                                fundamental_seed=simulator._derive_seed("fundamental"))
        self._simulator = simulator
        simulator._recorder = self

    def _attached(self) -> MarketSimulator:
        if self._simulator is None:
            raise RuntimeError("recorder is not attached")
        if self._simulator._stepping or self._simulator._registering:
            raise RuntimeError("recorder lifecycle changes require an idle simulator")
        return self._simulator

    def finalize(self) -> None:
        """Capture a final checkpoint, without adding duplicate snapshot rows."""
        simulator = self._attached()
        with self._capture():
            self._refresh_metadata(simulator)
            self._between_events()
            if simulator.state is not SimulatorState.FAILED:
                self._sample(simulator, force=True)

    def detach(self) -> None:
        """Finalize and stop recording. Existing records remain available."""
        simulator = self._attached()
        try:
            self.finalize()
        finally:
            if self._simulator is not None:
                simulator._exchange.set_request_recording(False)
                simulator._recorder = None
                self._simulator = None

    @contextmanager
    def _capture(self) -> Iterator[None]:
        try:
            yield
        except BaseException as error:
            self._abort(error)
            raise

    def _abort(self, error: BaseException) -> None:
        # A recorder failure is independent of simulator execution failure.
        self._error = type(error).__name__
        simulator = self._simulator
        if simulator is not None:
            simulator._exchange.set_request_recording(False)
            simulator._recorder = None
            self._simulator = None

    def _refresh_metadata(self, simulator: MarketSimulator) -> None:
        self._trader_ids = simulator.trader_ids
        assert self._experiment is not None
        self._experiment["traders"] = [
            dict(trader_id=info.trader_id, agent_type=info.agent_type,
                 activation_weight=info.activation_weight,
                 initial_cash=simulator.get_portfolio(info.trader_id).initial_cash,
                 seed=self._export_seed(simulator._registrations[info.trader_id].seed))
            for info in simulator.get_trader_info()
        ]
        self._completed_events = simulator.event_count

    @staticmethod
    def _export_seed(seed: Any) -> Any:
        if isinstance(seed, bytes):
            return {"type": "bytes", "hex": seed.hex()}
        return seed

    def _initial_snapshot(self) -> None:
        simulator = self._simulator
        assert simulator is not None
        with self._capture():
            if (self._config.portfolio_trader_ids is not None and "portfolios" in self._rows
                    and not set(self._config.portfolio_trader_ids) <= set(simulator.trader_ids)):
                raise ValueError("portfolio selection contains an unregistered trader")
            self._refresh_metadata(simulator)
            self._between_events()
            self._sample(simulator, force=True)

    def _between_events(self) -> None:
        simulator = self._simulator
        assert simulator is not None
        if "orders" in self._rows or "trades" in self._rows:
            with self._capture():
                event = simulator.event_count if self._failed_event is None else self._failed_event
                self._drain(simulator, event, simulator.timestamp, "outside_activation")

    def _completed(self, event: SimulationEvent, signal: float | None,
                   diagnostics: list[tuple[str, float]] | None) -> None:
        simulator = self._simulator
        assert simulator is not None
        self._completed_events = event.event_index
        with self._capture():
            self._drain(simulator, event.event_index, event.timestamp, "activation")
            if "activations" in self._rows:
                self._rows["activations"].append(dict(
                    event_index=event.event_index, timestamp=event.timestamp, time=event.time,
                    trader_id=event.trader_id, agent_type=event.agent_type,
                ))
            self._agent_observations(event.event_index, event.timestamp, event.trader_id,
                                     signal, diagnostics)
            self._sample(simulator)

    def _failed(self, event_index: int, trader_id: int | None, signal: float | None,
                diagnostics: list[tuple[str, float]] | None) -> None:
        simulator = self._simulator
        assert simulator is not None
        self._failed_event = event_index
        self._drain(simulator, event_index, simulator.timestamp, "failed_activation")
        if trader_id is not None:
            self._agent_observations(event_index, simulator.timestamp, trader_id, signal, diagnostics)

    def _agent_observations(self, event: int, timestamp: int, trader_id: int,
                            signal: float | None,
                            diagnostics: list[tuple[str, float]] | None) -> None:
        key = dict(event_index=event, timestamp=timestamp, trader_id=trader_id)
        if "private_signals" in self._rows and signal is not None:
            self._rows["private_signals"].append(dict(**key, signal=signal))
        if diagnostics:
            self._rows["diagnostics"].extend(
                dict(**key, observation_index=index, name=name, value=value)
                for index, (name, value) in enumerate(diagnostics, 1)
            )

    def _drain(self, simulator: MarketSimulator, event: int, timestamp: int, phase: str) -> None:
        if "orders" not in self._rows and "trades" not in self._rows:
            return
        if event != self._request_event:
            self._request_event, self._request_index = event, 0
        for request in simulator._exchange.drain_recorded_requests():
            self._request_index += 1
            key = dict(event_index=event, request_index=self._request_index, phase=phase)
            if "orders" in self._rows:
                bid, ask = request.best_bid_before, request.best_ask_before
                self._rows["orders"].append(dict(
                    **key, timestamp=timestamp if request.timestamp is None else request.timestamp,
                    trader_id=request.trader_id, order_id=request.order_id,
                    action="cancel" if request.timestamp is None else "submit",
                    side=None if request.side is None else request.side.name,
                    order_type=None if request.order_type is None else request.order_type.name,
                    requested_price=request.requested_price, requested_quantity=request.requested_quantity,
                    success=request.success, filled_quantity=request.filled_quantity,
                    remaining_quantity=request.remaining_quantity, cancelled_quantity=request.cancelled_quantity,
                    status=None if request.status is None else request.status.name,
                    exchange_reject_reason=request.reject_reason.name,
                    risk_reject_reason=request.risk_reject_reason.name, best_bid_before=bid,
                    best_ask_before=ask, midpoint_before=None if bid is None or ask is None else (bid + ask) / 2,
                ))
            if "trades" in self._rows:
                self._rows["trades"].extend(
                    dict(**key, trade_id=trade.id, timestamp=trade.timestamp, sequence=trade.sequence,
                         price=trade.price, quantity=trade.quantity, buyer_id=trade.buyer_id,
                         seller_id=trade.seller_id, buy_order_id=trade.buy_order_id,
                         sell_order_id=trade.sell_order_id, aggressor_side=trade.aggressor_side.name)
                    for trade in request.trades
                )

    def _save_snapshot(self, name: str, event: int, rows: list[dict[str, Any]]) -> None:
        dataset = self._rows[name]
        previous = self._snapshot_tail.get(name)
        if previous is not None and previous[0] == event:
            del dataset[previous[1]:]
        self._snapshot_tail[name] = event, len(dataset)
        dataset.extend(rows)

    def _sample(self, simulator: MarketSimulator, *, force: bool = False) -> None:
        event = simulator.event_count
        key = dict(event_index=event, timestamp=simulator.timestamp)
        config = self._config
        market_due = "market" in self._rows and (force or event % config.market_interval == 0)
        book_due = "orderbook" in self._rows and (force or event % config.orderbook_interval == 0)
        portfolio_due = "portfolios" in self._rows and (force or event % config.portfolio_interval == 0)
        if "fundamental" in self._rows:
            self._save_snapshot("fundamental", event, [
                dict(**key, time=simulator.time, fundamental_value=simulator.fundamental_value)
            ])
        if not (market_due or book_due or portfolio_due):
            return
        market = simulator.get_market_snapshot(config.depth) if simulator.agent_count else None
        bids, asks = (market.bids, market.asks) if market is not None else ([], [])
        if market_due:
            self._save_snapshot("market", event, [dict(
                **key, time=simulator.time,
                best_bid=None if market is None else market.best_bid,
                best_ask=None if market is None else market.best_ask,
                midpoint=None if market is None else market.mid_price,
                spread=None if market is None else market.spread,
                last_trade_price=None if market is None else market.last_trade_price,
                best_bid_quantity=bids[0].quantity if bids else None,
                best_ask_quantity=asks[0].quantity if asks else None,
                bid_depth_quantity=sum(level.quantity for level in bids) if bids else None,
                ask_depth_quantity=sum(level.quantity for level in asks) if asks else None,
                imbalance=None if market is None else market.imbalance,
            )])
        if book_due:
            self._save_snapshot("orderbook", event, [
                dict(**key, side=side, price=level.price, quantity=level.quantity)
                for side, levels in (("BUY", bids), ("SELL", asks)) for level in levels
            ])
        if portfolio_due:
            mark = None if market is None else market.mid_price
            if mark is None and market is not None:
                mark = market.last_trade_price
            ids = simulator.trader_ids if config.portfolio_trader_ids is None else config.portfolio_trader_ids
            self._save_snapshot("portfolios", event, [
                self._portfolio_row(simulator, trader_id, mark, key) for trader_id in ids
            ])

    @staticmethod
    def _portfolio_row(simulator: MarketSimulator, trader_id: int, mark: float | None,
                       key: dict[str, int]) -> dict[str, Any]:
        portfolio = simulator.get_portfolio(trader_id)
        exposure = simulator.get_exposure(trader_id)
        cash_change = portfolio.cash - portfolio.initial_cash
        if portfolio.position == 0:
            unrealized, equity, total_pnl = 0.0, portfolio.cash, cash_change
        elif mark is None:
            unrealized, equity, total_pnl = None, None, None
        else:
            unrealized = (mark - portfolio.average_entry_price) * portfolio.position
            marked_position = mark * portfolio.position
            equity = portfolio.cash + marked_position
            total_pnl = cash_change + marked_position
        return dict(
            **key, trader_id=trader_id, initial_cash=portfolio.initial_cash, cash=portfolio.cash,
            position=portfolio.position, average_entry_price=portfolio.average_entry_price,
            realized_pnl=portfolio.realized_pnl, unrealized_pnl=unrealized,
            total_pnl=total_pnl, equity=equity,
            mark_price=mark, reserved_cash=exposure.reserved_cash,
            outstanding_buy_quantity=exposure.outstanding_buy_quantity,
            outstanding_sell_quantity=exposure.outstanding_sell_quantity,
            active_order_count=exposure.active_order_count,
        )

    def get_dataset(self, name: str, *, trader_id: int | None = None) -> list[dict[str, Any]]:
        """Copy a research dataset, optionally selecting one trader's own rows/trades."""
        if name not in _SCHEMAS:
            raise KeyError(name)
        if trader_id is not None:
            _bounded_integer(trader_id, "trader_id", 0, 2**64 - 1)
            if name == "trades":
                return [row.copy() for row in self._rows.get(name, ())
                        if trader_id in (row["buyer_id"], row["seller_id"])]
            if name not in _TRADER_DATASETS:
                raise ValueError(f"{name} has no trader filter")
            return [row.copy() for row in self._rows.get(name, ()) if row["trader_id"] == trader_id]
        return [row.copy() for row in self._rows.get(name, ())]

    def export_research(self, directory: str | Path) -> None:
        """Write enabled datasets and privileged metadata into an empty directory."""
        self._export(Path(directory), None)

    def export_trader(self, directory: str | Path, trader_id: int) -> None:
        """Write public data and one trader's own records to an empty directory."""
        _bounded_integer(trader_id, "trader_id", 0, 2**64 - 1)
        self._export(Path(directory), trader_id)

    def _export(self, directory: Path, trader_id: int | None) -> None:
        if self._simulator is not None:
            self.finalize()
        if self._experiment is None:
            raise RuntimeError("attach the recorder before exporting")
        if trader_id is not None and trader_id not in self._trader_ids:
            raise KeyError(trader_id)
        directory.mkdir(parents=True, exist_ok=True)
        if any(directory.iterdir()):
            raise FileExistsError(f"export directory must be empty: {directory}")
        config: dict[str, Any] = dict(schema_version=1, mark_policy=_MARK_POLICY)
        summary = dict(completed_events=self._completed_events)
        if trader_id is None:
            config.update(
                experiment=self._experiment, metadata=self._metadata,
                recording=dict(enabled=self._config.enabled, datasets=sorted(self._rows),
                               market_interval=self._config.market_interval,
                               portfolio_interval=self._config.portfolio_interval,
                               orderbook_interval=self._config.orderbook_interval,
                               depth=self._config.depth, portfolio_trader_ids=self._config.portfolio_trader_ids),
            )
            summary.update(rows={name: len(rows) for name, rows in self._rows.items()},
                           failed_event=self._failed_event, recording_error=self._error)
            for name, rows in self._rows.items():
                self._write_csv(directory, name, _SCHEMAS[name], rows)
        else:
            config["trader_id"] = trader_id
            for name in ("market", "orderbook", "orders", "portfolios", "diagnostics", "private_signals"):
                if name not in self._rows:
                    continue
                if name in _TRADER_DATASETS:
                    rows = self.get_dataset(name, trader_id=trader_id)
                else:
                    rows = self._rows[name]
                for row in rows if name == "orders" else ():
                    if row["action"] == "cancel" and row["status"] is None:
                        row["order_id"] = None
                        if row["exchange_reject_reason"] == "NOT_ORDER_OWNER":
                            row["exchange_reject_reason"] = "ORDER_NOT_FOUND"
                    # Request indices can expose the number of another trader's requests.
                    row["request_index"] = None
                self._write_csv(directory, name, _SCHEMAS[name], rows)
            if "trades" in self._rows:
                self._write_csv(directory, "trades", _PUBLIC_TRADES,
                                ({key: row[key] for key in _PUBLIC_TRADES} for row in self._rows["trades"]))
                self._write_csv(directory, "executions", _OWN_EXECUTIONS, (
                    dict(**{key: row[key] for key in _PUBLIC_TRADES},
                         buy_order_id=row["buy_order_id"] if row["buyer_id"] == trader_id else None,
                         sell_order_id=row["sell_order_id"] if row["seller_id"] == trader_id else None)
                    for row in self._rows["trades"] if trader_id in (row["buyer_id"], row["seller_id"])
                ))
        for name, value in (("config", config), ("summary", summary)):
            with (directory / f"{name}.json").open("x", encoding="utf-8") as file:
                json.dump(value, file, indent=2, sort_keys=True, allow_nan=False)
                file.write("\n")

    @staticmethod
    def _write_csv(directory: Path, name: str, fields: tuple[str, ...],
                   rows: Iterable[dict[str, Any]]) -> None:
        with (directory / f"{name}.csv").open("x", encoding="utf-8", newline="") as file:
            writer = csv.DictWriter(file, fieldnames=fields)
            writer.writeheader()
            writer.writerows(rows)
