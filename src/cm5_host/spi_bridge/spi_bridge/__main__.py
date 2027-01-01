# =============================================================================
# HYDRA-UMC - python -m spi_bridge: starts the local HTTP service and, when asked, the publisher of the CAN error counters
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see repo root LICENSE
# =============================================================================
"""`python -m spi_bridge serve --spi-device /dev/spidev0.0 --gpio-chip /dev/gpiochip4 --gpio-line 17 --hmac-key-file FILE`

The HMAC key of the firmware images comes from a file (32 bytes, raw or 64 hexadecimal characters), never from the command line. With
`--collector-url` and at least one `--counter-target tier:slot[:relay]` the service also reads the error counters of those boards every
`--counter-interval` seconds and sends them to HYDRA-UMC-TELEMETRY-COLLECTOR; the collector token comes from `--collector-token-file`
or `HYDRA_UMC_SPI_BRIDGE_COLLECTOR_TOKEN`.

With `--zones-state-url` (the safety zones service, off by default) the service also sends the heartbeat of the safety-zones chain to the brain every
`--zones-period` seconds, and only while the verdict of `GET /state` is READY and not older than `--zones-max-age` seconds (see `zones_heartbeat.py`); the token of
that service comes from `--zones-token-file` or `HYDRA_UMC_SPI_BRIDGE_ZONES_TOKEN`.
"""

from __future__ import annotations

import argparse
import os
import sys
import threading
from pathlib import Path

from .http_service import serve
from .telemetry_publisher import CounterPublisher, parse_target
from .transport import DEFAULT_READY_TIMEOUT_SECONDS, open_spi_transport
from .zones_heartbeat import ZonesHeartbeat, fetch_state

COLLECTOR_TOKEN_ENV = "HYDRA_UMC_SPI_BRIDGE_COLLECTOR_TOKEN"
ZONES_TOKEN_ENV = "HYDRA_UMC_SPI_BRIDGE_ZONES_TOKEN"
SERVICE_TOKEN_ENV = "HYDRA_UMC_SPI_BRIDGE_TOKEN"
MIN_SERVICE_TOKEN = 16


def read_hmac_key(path: str) -> bytes:
    raw = Path(path).read_bytes().strip()
    if len(raw) == 64:
        try:
            return bytes.fromhex(raw.decode("ascii"))
        except (ValueError, UnicodeDecodeError):
            pass
    if len(raw) == 32:
        return raw
    raise ValueError("the HMAC key file must hold 32 bytes or 64 hexadecimal characters")


def read_token(path: str | None, environ: dict[str, str]) -> str | None:
    if path:
        token = Path(path).read_text(encoding="utf-8-sig").strip()
    else:
        token = environ.get(COLLECTOR_TOKEN_ENV, "").strip()
    return token or None


def read_service_token(path: str | None, environ: dict[str, str]) -> str | None:
    """The token callers of this service must send: from --token-file, else from the file or the value the environment names; None when none is set."""
    path = path or environ.get(SERVICE_TOKEN_ENV + "_FILE", "").strip() or None
    token = Path(path).read_text(encoding="utf-8-sig").strip() if path else environ.get(SERVICE_TOKEN_ENV, "").strip()
    if not token:
        if path:
            raise ValueError("the token file is empty")
        return None
    if len(token) < MIN_SERVICE_TOKEN:
        raise ValueError(f"the token of the service must have at least {MIN_SERVICE_TOKEN} characters")
    return token


def build_publisher(args: argparse.Namespace, transport, bus_lock: threading.Lock, environ: dict[str, str]) -> CounterPublisher | None:
    """The publisher the arguments ask for, or None when they ask for none."""

    if not args.collector_url:
        if args.counter_target:
            raise ValueError("--counter-target needs --collector-url")
        return None
    if not args.counter_target:
        raise ValueError("--collector-url needs at least one --counter-target")
    targets = [parse_target(text) for text in args.counter_target]
    return CounterPublisher(
        transport,
        bus_lock,
        targets,
        args.collector_url,
        token=read_token(args.collector_token_file, environ),
        interval_seconds=args.counter_interval,
    )


def build_zones_heartbeat(args: argparse.Namespace, transport, bus_lock: threading.Lock, environ: dict[str, str]) -> ZonesHeartbeat | None:
    """The sender of the heartbeat the arguments ask for, or None when they ask for none."""

    if not args.zones_state_url:
        return None
    if args.zones_token_file:
        token = Path(args.zones_token_file).read_text(encoding="utf-8-sig").strip() or None
    else:
        token = environ.get(ZONES_TOKEN_ENV, "").strip() or None
    url = args.zones_state_url
    return ZonesHeartbeat(
        transport,
        bus_lock,
        lambda: fetch_state(url, token, timeout_seconds=max(args.zones_period, 0.5)),
        period_seconds=args.zones_period,
        max_age_seconds=args.zones_max_age,
        caller_observation=args.zones_allow_caller_observation,
    )


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="python -m spi_bridge")
    commands = parser.add_subparsers(dest="command", required=True)
    run = commands.add_parser("serve", help="start the local HTTP service")
    run.add_argument("--spi-device", default="/dev/spidev0.0")
    run.add_argument("--gpio-chip", required=True)
    run.add_argument("--gpio-line", type=int, required=True)
    run.add_argument("--spi-speed-hz", type=int, default=10_000_000)
    run.add_argument("--ready-timeout", type=float, default=DEFAULT_READY_TIMEOUT_SECONDS, help="longest wait for HYDRA_DATA_READY after a transfer, in seconds (0 does not wait)")
    run.add_argument("--hmac-key-file", required=True)
    run.add_argument("--host", default="127.0.0.1")
    run.add_argument("--token-file", help="file with the token every caller must send (or HYDRA_UMC_SPI_BRIDGE_TOKEN / _FILE); without one nothing can be flashed or erased, and only 127.0.0.1 can be listened on")
    run.add_argument("--allow-writes-without-token", action="store_true", help="bench only: let any program of this machine flash and erase without a token")
    run.add_argument("--port", type=int, default=8765)
    run.add_argument("--enable-fram-erase", action="store_true", help="offer the F-RAM erase and self-test of the controller boards (off by default; the board has its own switch and no chip driver yet)")
    run.add_argument("--enable-node-health", action="store_true", help="offer GET /node-health?slot=N, the last health frame the brain heard from a board (off by default; the firmware needs HYDRA_SPI_HEALTH=1)")
    run.add_argument("--collector-url", help="HYDRA-UMC-TELEMETRY-COLLECTOR base address, for example http://127.0.0.1:8092")
    run.add_argument("--collector-token-file")
    run.add_argument("--counter-target", action="append", default=[], help="tier:slot or tier:slot:relay; repeat for each board")
    run.add_argument("--counter-interval", type=float, default=10.0)
    run.add_argument("--zones-state-url", help="base address of the safety zones service; turns on the heartbeat of the chain to the brain (off by default)")
    run.add_argument("--zones-token-file")
    run.add_argument("--zones-period", type=float, default=0.1, help="seconds between two heartbeats (the brain tolerates HYDRA_SPI_ZONES_MAX_AGE_MS)")
    run.add_argument("--zones-max-age", type=float, default=1.0, help="the oldest verdict of the service that still counts as healthy, in seconds")
    run.add_argument("--zones-allow-caller-observation", action="store_true", help="also count a verdict that rests on what a caller of the zones service sent, not on its observer (off by default)")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = make_parser().parse_args(argv)
    try:
        key = read_hmac_key(args.hmac_key_file)
        transport = open_spi_transport(args.spi_device, args.gpio_chip, args.gpio_line, spi_speed_hz=args.spi_speed_hz, ready_timeout_seconds=args.ready_timeout)
        bus_lock = threading.Lock()
        publisher = build_publisher(args, transport, bus_lock, dict(os.environ))
        heartbeat = build_zones_heartbeat(args, transport, bus_lock, dict(os.environ))
        token = read_service_token(args.token_file, dict(os.environ))
        server = serve(
            transport, key, host=args.host, port=args.port, bus_lock=bus_lock, fram_erase=args.enable_fram_erase, node_health=args.enable_node_health,
            token=token, writes_without_token=args.allow_writes_without_token,
        )
    except (ValueError, OSError, RuntimeError) as error:
        print(f"[spi-bridge] {error}", file=sys.stderr)
        return 2
    if token is None:
        if args.allow_writes_without_token:
            print("[spi-bridge] WARNING: no token: any program of this machine can flash the boards and erase the F-RAM")
        else:
            print("[spi-bridge] no token: reads only; flashing and erasing answer 403 until --token-file is given")
    stop = None
    if publisher is not None:
        _, stop = publisher.start()
        print(f"[spi-bridge] sending the CAN error counters of {len(args.counter_target)} board(s) to {args.collector_url}")
    stop_heartbeat = None
    if heartbeat is not None:
        _, stop_heartbeat = heartbeat.start()
        print(f"[spi-bridge] sending the heartbeat of the safety zones to the brain while {args.zones_state_url} says READY")
    print(f"[spi-bridge] HTTP service on {args.host}:{args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        if stop is not None:
            stop.set()
        if stop_heartbeat is not None:
            stop_heartbeat.set()
        server.server_close()
        transport.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
