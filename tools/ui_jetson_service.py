#!/usr/bin/env python3
# =============================================================================
# HYDRA-UMC - tools/ui_jetson_service.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The service of the Jetson side of the display link: it joins the decision logic of `tools/ui_jetson_side.py` to three sources and one wire.

* the wire is a `SlaveEndpoint` (what the master sends is read, the answer is written); the endpoint of the real kernel interface is not chosen yet, so only a double
  (`FakeSlave`) and a closed endpoint that refuses to start (`ClosedSlave`) exist here;
* the status comes from the verdict of the safety-zones service (`GET /state`): only a READY verdict that the observer reported and that is not older than the age in
  `config/jetson_link.cfg` is `ready`; a service that is down, silent, old or saying something else is `unknown`, never a better level than the service gave;
* the pictures are the newest JPEG of each camera folder (`camera<N>/latest.jpg`), seen only when the file is complete (a JPEG that starts and ends with its markers) and
  at most `max_picture_age_s` old.

The service is off unless `[service] enabled = 1`. It holds no state that a lost frame can corrupt: a request that cannot be trusted is not answered. Evidence: simulator;
nothing here ran on a Jetson."""
from __future__ import annotations

import configparser
import json
import os
import sys
import time
import urllib.error
import urllib.request
from collections.abc import Callable
from datetime import UTC, datetime
from pathlib import Path
from typing import Any, Protocol

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ui_jetson_side as side  # noqa: E402
import ui_pin_order as pin_order  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
CONFIG_PATH = ROOT / "config" / "jetson_link.cfg"
MAX_STATE_BYTES = 64 * 1024
MAX_PICTURE_BYTES = 512 * 1024
LEVELS = {"READY": 0, "WARNING": 1, "DANGER": 2, "INHIBITED": 3, "FAULT": 4, "SAFE_STOP": 4}
UNKNOWN = 5


class ConfigError(ValueError):
    pass


class SlaveEndpoint(Protocol):
    def receive(self, timeout_s: float) -> bytes | None: ...
    def send(self, frame: bytes) -> None: ...


class FakeSlave:
    """A double of the SPI slave endpoint: the requests are queued by the test and the answers are kept."""

    def __init__(self, requests: list[bytes] | None = None) -> None:
        self.requests, self.sent = list(requests or []), []

    def receive(self, timeout_s: float) -> bytes | None:
        return self.requests.pop(0) if self.requests else None

    def send(self, frame: bytes) -> None:
        self.sent.append(frame)


class ClosedSlave:
    """The endpoint that is chosen until a real kernel interface is: it refuses to be used, so a service started by mistake does nothing."""

    def receive(self, timeout_s: float) -> bytes | None:
        raise RuntimeError("no SPI slave endpoint is configured on this machine")

    def send(self, frame: bytes) -> None:
        raise RuntimeError("no SPI slave endpoint is configured on this machine")


def load_config(path: Path = CONFIG_PATH) -> dict[str, Any]:
    parser = configparser.ConfigParser(interpolation=None)
    if not parser.read(path, encoding="utf-8"):
        raise ConfigError(f"cannot read {path}")
    try:
        config = {
            "enabled": parser.getint("service", "enabled"),
            "zones_url": parser.get("service", "zones_state_url").strip(),
            "state_timeout_s": parser.getfloat("service", "state_timeout_s"),
            "max_state_age_s": parser.getfloat("service", "max_state_age_s"),
            "picture_dir": parser.get("service", "picture_dir").strip(),
            "cameras": parser.getint("service", "cameras"),
            "max_picture_age_s": parser.getfloat("service", "max_picture_age_s"),
            "receive_timeout_s": parser.getfloat("service", "receive_timeout_s"),
            "pin_order_enabled": parser.getint("pin_order", "enabled"),
            "pin_order_spool": parser.get("pin_order", "spool_dir").strip(),
        }
    except (configparser.Error, ValueError) as error:
        raise ConfigError(str(error)) from error
    if config["enabled"] not in (0, 1):
        raise ConfigError("enabled must be 0 or 1")
    if config["pin_order_enabled"] not in (0, 1) or not config["pin_order_spool"]:
        raise ConfigError("[pin_order] needs enabled 0 or 1 and a spool_dir")
    if not 1 <= config["cameras"] <= 8:
        raise ConfigError("cameras must be 1 to 8")
    for key in ("state_timeout_s", "max_state_age_s", "max_picture_age_s", "receive_timeout_s"):
        if not 0 < config[key] <= 3600:
            raise ConfigError(f"{key} out of range")
    return config


def parse_utc(text: object) -> datetime | None:
    if not isinstance(text, str):
        return None
    try:
        moment = datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError:
        return None
    return moment if moment.tzinfo is not None else None


def level_of(document: Any, now: datetime, max_age_s: float, future_s: float = 0.5) -> int:
    """The level of the panel for one verdict of the service. Anything that is not a fresh, observed verdict is `unknown`: the panel shows what it cannot confirm."""
    if not isinstance(document, dict) or document.get("observationSource") != "observer":
        return UNKNOWN
    state = document.get("sdkSafetyState")
    if not isinstance(state, dict):
        return UNKNOWN
    level = LEVELS.get(state.get("state")) if isinstance(state.get("state"), str) else None
    moment = parse_utc(state.get("timestamp_utc"))
    if level is None or moment is None:
        return UNKNOWN
    age = (now - moment).total_seconds()
    return level if -future_s <= age <= max_age_s else UNKNOWN


def fetch_state(base_url: str, timeout_s: float) -> Any:
    """The verdict as JSON, or None for any failure (nothing is invented)."""
    try:
        with urllib.request.urlopen(base_url.rstrip("/") + "/state", timeout=timeout_s) as response:  # noqa: S310 - the URL is the local service of the config
            raw = response.read(MAX_STATE_BYTES + 1)
        if len(raw) > MAX_STATE_BYTES:
            return None
        return json.loads(raw)
    except (urllib.error.URLError, OSError, ValueError):
        return None


def read_load_and_temperature() -> tuple[int, float]:
    """The load (percent of one minute against the cores) and the temperature of the machine, or (0, 0.0) where the system does not say."""
    try:
        cores = max(1, os.cpu_count() or 1)
        load = int(round(os.getloadavg()[0] * 100 / cores))
    except (AttributeError, OSError):
        load = 0
    try:
        temperature = int(Path("/sys/class/thermal/thermal_zone0/temp").read_text(encoding="ascii").strip()) / 1000.0
    except (OSError, ValueError):
        temperature = 0.0
    return load, temperature


def make_status_provider(config: dict[str, Any], fetch: Callable[[str, float], Any] = fetch_state, clock: Callable[[], datetime] | None = None,
                         system: Callable[[], tuple[int, float]] = read_load_and_temperature) -> Callable[[int], side.StatusReading]:
    def status(now_ms: int) -> side.StatusReading:
        now = clock() if clock else datetime.now(UTC)
        level = level_of(fetch(config["zones_url"], config["state_timeout_s"]), now, config["max_state_age_s"])
        load, temperature = system()
        return side.StatusReading(level, load, temperature)

    return status


def is_whole_jpeg(data: bytes) -> bool:
    return 4 <= len(data) <= MAX_PICTURE_BYTES and data[:2] == b"\xff\xd8" and data[-2:] == b"\xff\xd9"


class DirectoryCameras:
    """Fills a `CameraSource` from `<picture_dir>/camera<N>/latest.jpg`. A file that is not a whole JPEG, is too old or is not a plain file is not published."""

    def __init__(self, source: side.CameraSource, picture_dir: Path, cameras: int, max_age_s: float) -> None:
        self.source, self.dir, self.cameras, self.max_age_s = source, picture_dir, cameras, max_age_s
        self.seen: dict[int, tuple[int, int]] = {}

    def refresh(self, now_s: float) -> None:
        for camera in range(self.cameras):
            path = self.dir / f"camera{camera}" / "latest.jpg"
            try:
                info = path.lstat()
                if not path.is_file() or path.is_symlink():
                    raise OSError("not a plain file")
                if now_s - info.st_mtime > self.max_age_s:
                    raise OSError("too old")
                signature = (info.st_mtime_ns, info.st_size)
                if self.seen.get(camera) == signature:
                    continue
                data = path.read_bytes()
            except OSError:
                self.source.pictures.pop(camera, None)
                self.seen.pop(camera, None)
                continue
            if is_whole_jpeg(data):
                self.source.publish(camera, data)
                self.seen[camera] = signature


class Service:
    def __init__(self, endpoint: SlaveEndpoint, jetson: side.JetsonSide, cameras: DirectoryCameras, receive_timeout_s: float) -> None:
        self.endpoint, self.jetson, self.cameras, self.timeout = endpoint, jetson, cameras, receive_timeout_s

    def step(self, now_ms: int) -> bool:
        """One exchange: read a request, answer it if it can be trusted. True when an answer was sent."""
        self.cameras.refresh(now_ms / 1000.0)
        request = self.endpoint.receive(self.timeout)
        if request is None:
            return False
        answer = self.jetson.answer(request, now_ms)
        if answer is None:
            return False
        self.endpoint.send(answer)
        return True


def build(config: dict[str, Any], endpoint: SlaveEndpoint | None = None, clock: Callable[[], float] = time.time) -> Service:
    cameras = side.CameraSource()
    relay = pin_order.PinOrderRelay(Path(config["pin_order_spool"])) if config["pin_order_enabled"] else None
    jetson = side.JetsonSide(make_status_provider(config), cameras, int(clock() * 1000), relay)
    return Service(endpoint or ClosedSlave(), jetson, DirectoryCameras(cameras, Path(config["picture_dir"]), config["cameras"], config["max_picture_age_s"]),
                   config["receive_timeout_s"])


def main(argv: list[str] | None = None) -> int:
    path = Path(argv[0]) if argv else CONFIG_PATH
    try:
        config = load_config(path)
    except ConfigError as error:
        print(f"ui_jetson_service: {error}", file=sys.stderr)
        return 2
    if not config["enabled"]:
        print("ui_jetson_service: off ([service] enabled = 0), nothing started")
        return 0
    service = build(config)
    while True:  # the closed endpoint raises on the first read: a service switched on without a wire stops instead of pretending
        service.step(int(time.time() * 1000))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
