#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_link_spi3.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The join between the exchange of the display with the Jetson (`tools/ui_link_spi.py`) and the host link of the gateway (`tools/host_link_master.py`, driver `HostLinkSpi3`) on the ONE
SPI3 peripheral and the ONE chip select (PA15) they share, as a simulator with a clock.

What the model fixes (docs/UI_LINK_SPI.md):
  - SPI3 and its chip select have one owner at a time. A transaction of the host link is one 128-byte frame; one exchange of the display is two transactions (the request, then the window of
    270 bytes) with the READY wait between them, and the display keeps the line from the request to the end of the window, because a host-link frame clocked in between would take the answer
    the host staged (`defer_host_link = 0` shows that cost: the window comes back with no frame and the exchange spends a try);
  - while the display holds the line the poll of the host link is deferred: nothing is clocked, no failure is counted and the frame it had staged stays staged;
  - the chip select stays high at least `cs_gap_us` between two transactions of anybody, and the host link keeps `host_window_ms` after every exchange of the display, so a display that asks
    all the time (the chunks of a picture follow each other) cannot starve it: an exchange asked for earlier waits the rest of the window out with the line free, and only then takes it;
  - the worst case of one exchange (every try used, every wait spent) must fit `max_hold_ms`: `check_join` refuses numbers that do not.
The driver does not have the entry point this needs yet (a raw transfer of up to 270 bytes with the line asked for and given back); nothing in the driver was changed. The speed of SPI3, the READY
pin and the Jetson side are not known. Evidence: simulator; nothing here has run on a board or on a Jetson."""
from __future__ import annotations

import configparser
from dataclasses import dataclass, field
from pathlib import Path

import host_link_master as hlm
import spi_frame as sf
import ui_link as link
import ui_link_spi as cable

ROOT = Path(__file__).resolve().parents[1]
CONFIG_PATH = ROOT / "config" / "ui_link_spi3.cfg"
LIMITS = {"bus_hz": (100_000, 50_000_000), "cs_gap_us": (0, 1000), "host_window_ms": (0, 1000), "max_hold_ms": (1, 1000)}
HOST = "host"
UI = "ui"


class BusError(RuntimeError):
    """The model was driven in a way the peripheral cannot be: two owners at once or a chip select taken while low."""


@dataclass(frozen=True)
class JoinConfig:
    bus_hz: int = 12_500_000
    cs_gap_us: int = 5
    host_window_ms: int = 2
    max_hold_ms: int = 100
    defer_host_link: bool = True

    def __post_init__(self) -> None:
        for name, (low, high) in LIMITS.items():
            value = getattr(self, name)
            if not isinstance(value, int) or isinstance(value, bool) or not low <= value <= high:
                raise cable.ConfigError(f"{name} must be a whole number from {low} to {high}")
        if not isinstance(self.defer_host_link, bool):
            raise cable.ConfigError("defer_host_link must be 0 or 1")


def load_join_config(path: Path = CONFIG_PATH) -> JoinConfig:
    parser = configparser.ConfigParser()
    if not parser.read(path, encoding="utf-8"):
        raise cable.ConfigError(f"{path} cannot be read")
    section = parser["join"]
    defer = section.getint("defer_host_link")
    if defer not in (0, 1):
        raise cable.ConfigError("defer_host_link must be 0 or 1")
    return JoinConfig(
        bus_hz=section.getint("bus_hz"),
        cs_gap_us=section.getint("cs_gap_us"),
        host_window_ms=section.getint("host_window_ms"),
        max_hold_ms=section.getint("max_hold_ms"),
        defer_host_link=bool(defer),
    )


def frame_time_us(join: JoinConfig, nbytes: int) -> int:
    """The time `nbytes` take on the wire, rounded up to a whole microsecond."""
    return -(-nbytes * 8 * 1_000_000 // join.bus_hz)


def worst_case_hold_us(join: JoinConfig, spi: cable.Config, request_bytes: int = cable.WINDOW) -> int:
    """The longest one exchange of the display can keep the line: every try used, every wait spent."""
    wait_ms = (spi.ready_timeout_polls - 1) * spi.ready_poll_ms if spi.ready_known else spi.answer_wait_ms
    per_try = frame_time_us(join, request_bytes) + frame_time_us(join, cable.WINDOW) + 2 * join.cs_gap_us + wait_ms * 1000
    return spi.max_attempts * per_try


def check_join(join: JoinConfig, spi: cable.Config) -> int:
    """Returns the worst-case hold in microseconds, or refuses numbers whose worst case is longer than `max_hold_ms`."""
    worst = worst_case_hold_us(join, spi)
    if worst > join.max_hold_ms * 1000:
        raise cable.ConfigError(f"one exchange of the display could keep the line {worst} us, more than max_hold_ms = {join.max_hold_ms}")
    return worst


class Spi3Bus:
    """SPI3 and its chip select: a clock in microseconds, one owner at a time and a log of every transaction."""

    def __init__(self, join: JoinConfig) -> None:
        self.join = join
        self.now_us = 0
        self.owner: str | None = None
        self.cs_low = False
        self.last_high_us: int | None = None
        self.log: list[tuple[int, str, int]] = []  # (start_us, owner, bytes)
        self.min_cs_gap_us: int | None = None
        self.hold_start_us = 0
        self.max_hold_us = 0
        self.last_ui_end_us: int | None = None

    def take(self, who: str) -> None:
        if self.owner is not None and self.owner != who:
            raise BusError(f"{who} asked for the line held by {self.owner}")
        self.owner = who
        if who == UI:
            self.hold_start_us = self.now_us

    def give(self, who: str) -> None:
        if self.owner != who:
            raise BusError(f"{who} gave back a line it does not hold")
        if who == UI:
            self.max_hold_us = max(self.max_hold_us, self.now_us - self.hold_start_us)
            self.last_ui_end_us = self.now_us
        self.owner = None

    def clock(self, who: str, nbytes: int) -> int:
        """One transaction: chip select low, `nbytes` clocked, chip select high. Returns when it started."""
        if self.cs_low:
            raise BusError("the chip select is already low")
        if self.last_high_us is not None:
            wait = self.last_high_us + self.join.cs_gap_us - self.now_us
            if wait > 0:
                self.now_us += wait
        start = self.now_us
        if self.last_high_us is not None:
            gap = start - self.last_high_us
            self.min_cs_gap_us = gap if self.min_cs_gap_us is None else min(self.min_cs_gap_us, gap)
        self.cs_low = True
        self.now_us += frame_time_us(self.join, nbytes)
        self.cs_low = False
        self.last_high_us = self.now_us
        self.log.append((start, who, nbytes))
        return start

    def transactions(self, who: str) -> int:
        return sum(1 for _, owner, _ in self.log if owner == who)


class HostWire:
    """The Jetson side of the host link as a double: an idle frame back for every transaction. `fail_on`: transactions (1-based) the peripheral refuses; `silent_on`: transactions answered with the
    floating line (0xFF everywhere); `corrupt_on`: transactions answered with a damaged frame."""

    def __init__(self, fail_on: set[int] | None = None, silent_on: set[int] | None = None, corrupt_on: set[int] | None = None) -> None:
        self.fail_on, self.silent_on, self.corrupt_on = fail_on or set(), silent_on or set(), corrupt_on or set()
        self.calls = 0
        self.sent: list[bytes] = []

    def transfer(self, wire: bytes) -> bytes | None:
        self.calls += 1
        self.sent.append(wire)
        if self.calls in self.fail_on:
            return None
        if self.calls in self.silent_on:
            return hlm.SILENCE
        incoming = bytearray(sf.build(0, 0, hlm.IDLE_TYPE, b"", sequence=self.calls & 0xFF))
        if self.calls in self.corrupt_on:
            incoming[3] ^= 0x01
        return bytes(incoming)


@dataclass
class JoinCounters:
    host_polls: int = 0
    host_deferred: int = 0
    intrusions: int = 0  # host-link transactions that landed between a request and its window (defer_host_link = 0 only)
    ui_asked: int = 0
    ui_answered: int = 0
    ui_failed: int = 0
    ui_refused: int = 0  # the line was not free
    window_waits: int = 0  # exchanges that waited for the window the host link is owed
    staged: int = 0


class SharedLine(cable.SimHost):
    """The line of the display exchange on the shared bus: the same host double as `ui_link_spi.SimHost` (faults included), with the time of every transaction and the rules of the join."""

    def __init__(self, sim: "JoinSim", jetson: link.FakeJetson, plan: cable.FaultPlan | None) -> None:
        super().__init__(jetson, plan)
        self.sim = sim

    def now_ms(self) -> int:
        return self.sim.bus.now_us // 1000

    def _spend(self, us: int) -> None:
        self.sim.bus.now_us += us
        self.sim.host_ticks_until(self.sim.bus.now_us)

    def acquire(self) -> bool:
        bus, join = self.sim.bus, self.sim.join
        self.acquisitions += 1
        if self.acquisitions in self.plan.busy_on or self.holding or bus.owner is not None:
            self.history.append("busy")
            self.sim.counters.ui_refused += 1
            return False
        if bus.last_ui_end_us is not None:
            owed = bus.last_ui_end_us + join.host_window_ms * 1000 - bus.now_us
            if owed > 0:  # the host link keeps its window: the exchange waits it out (the line is free meanwhile, so the host link runs in it)
                self.sim.counters.window_waits += 1
                self._spend(owed)
                if bus.owner is not None:
                    self.history.append("busy")
                    self.sim.counters.ui_refused += 1
                    return False
        bus.take(UI)
        self.holding = True
        self.history.append("acquire")
        return True

    def release(self) -> None:
        self.holding = False
        self.history.append("release")
        self.sim.bus.give(UI)

    def send(self, frame: bytes) -> bool:
        ok = super().send(frame)
        self.sim.bus.clock(UI, len(frame))
        self.sim.host_ticks_until(self.sim.bus.now_us)
        return ok

    def receive(self, length: int) -> bytes | None:
        window = super().receive(length)
        self.sim.bus.clock(UI, length)
        self.sim.host_ticks_until(self.sim.bus.now_us)
        return window

    def pause_ms(self, ms: int) -> None:
        self.clock_ms += ms
        self._spend(ms * 1000)

    def lose_staged_answer(self) -> None:
        """A host-link frame was clocked between the request and the window: the host shifted its answer out into that frame."""
        self._staged = bytes([cable.IDLE]) * cable.WINDOW


@dataclass
class Report:
    ui: cable.Counters
    host: hlm.Counters
    join: JoinCounters
    max_hold_us: int
    min_cs_gap_us: int | None
    host_transactions: int
    ui_transactions: int
    longest_host_silence_us: int
    pictures: int
    events: list[tuple[str, tuple[int, ...]]] = field(default_factory=list)


class JoinSim:
    """Both users of SPI3 on one clock. The host link polls every `host_tick_ms` and gets a frame staged every `stage_every_ms`; the display asks every `ui_period_ms` through `ui_link.LinkMaster`
    over the adapter. Everything is deterministic: the faults come from fixed plans or seeds."""

    def __init__(self, jetson: link.FakeJetson | None = None, plan: cable.FaultPlan | None = None, spi: cable.Config | None = None, join: JoinConfig | None = None,
                 host_cfg: dict | None = None, wire: HostWire | None = None, host_tick_ms: int = 1, ui_period_ms: int = 200, stage_every_ms: int = 10) -> None:
        self.join = join or JoinConfig()
        self.spi = spi or cable.Config()
        check_join(self.join, self.spi)
        self.bus = Spi3Bus(self.join)
        self.counters = JoinCounters()
        self.jetson = jetson or link.FakeJetson(link.make_jpeg(900, seed=3))
        self.line = SharedLine(self, self.jetson, plan)
        self.adapter = cable.UiLinkSpi(self.line, self.spi)
        self.wire = wire or HostWire()
        self.master = hlm.HostLinkMaster(host_cfg or hlm.load_config(), self._host_transfer, lambda: False, lambda frame: None)
        self.display = link.LinkMaster(host=cable.AdapterHost(self.adapter), max_jpeg_bytes=4096)
        self.host_tick_us = host_tick_ms * 1000
        self.ui_period_us = ui_period_ms * 1000
        self.stage_every_us = stage_every_ms * 1000
        self.next_host_us = 0
        self.next_ui_us = 0
        self.next_stage_us = 0
        self.events: list[tuple[str, tuple[int, ...]]] = []
        self._last_host_us: int | None = None
        self._longest_silence_us = 0

    # the host link, through the bus
    def _host_transfer(self, wire: bytes) -> bytes | None:
        bus = self.bus
        if bus.owner == UI:
            self.counters.intrusions += 1
            self.line.lose_staged_answer()
            bus.clock(HOST, sf.FRAME_SIZE)  # lands between the request and the window of the display
        else:
            bus.take(HOST)
            bus.clock(HOST, sf.FRAME_SIZE)
            bus.give(HOST)
        end = bus.now_us
        if self._last_host_us is not None:
            self._longest_silence_us = max(self._longest_silence_us, end - self._last_host_us)
        self._last_host_us = end
        return self.wire.transfer(wire)

    def host_ticks_until(self, until_us: int) -> None:
        """The polls of the host link that fall due up to `until_us`: deferred while the display holds the line, run otherwise."""
        while self.next_host_us <= until_us:
            tick = self.next_host_us
            self.next_host_us += self.host_tick_us
            while self.next_stage_us <= tick:
                if self.master.stage(b"\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00"):
                    self.counters.staged += 1
                self.next_stage_us += self.stage_every_us
            if self.bus.owner == UI and self.join.defer_host_link:
                self.counters.host_deferred += 1
                continue
            self.counters.host_polls += 1
            self.master.poll(tick // 1000)

    def run(self, duration_ms: int) -> Report:
        end = duration_ms * 1000
        while True:
            upcoming = min(self.next_host_us, self.next_ui_us)
            if upcoming >= end:
                break
            if self.next_host_us <= self.next_ui_us:
                self.bus.now_us = max(self.bus.now_us, self.next_host_us)
                self.host_ticks_until(self.next_host_us)
            else:
                self.bus.now_us = max(self.bus.now_us, self.next_ui_us)
                self.next_ui_us += self.ui_period_us
                before = self.adapter.counters.answered
                asked_before = self.adapter.counters.exchanges + self.counters.ui_refused
                self.events += self.display.step(self.bus.now_us // 1000)
                self.counters.ui_asked += (self.adapter.counters.exchanges + self.counters.ui_refused) - asked_before
                self.counters.ui_answered += self.adapter.counters.answered - before
                self.host_ticks_until(self.bus.now_us)
        self.counters.ui_failed = self.adapter.counters.gave_up
        return Report(
            ui=self.adapter.counters,
            host=self.master.counters,
            join=self.counters,
            max_hold_us=self.bus.max_hold_us,
            min_cs_gap_us=self.bus.min_cs_gap_us,
            host_transactions=self.bus.transactions(HOST),
            ui_transactions=self.bus.transactions(UI),
            longest_host_silence_us=self._longest_silence_us,
            pictures=len(self.display.pictures),
            events=self.events,
        )
