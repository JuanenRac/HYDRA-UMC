# =============================================================================
# HYDRA-UMC - Real CM5 <-> STM32H745 SPI transport
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see repo root LICENSE
# =============================================================================
"""Real SPI + GPIO transport for the STM32H745 SPI-OTA link - the piece
`src/cm5_host/ipc_driver/` (C) was left as a "STARTING POINT ONLY" skeleton
for (see its own README). Reimplemented here in Python rather than
finishing the C skeleton, so it can reuse the same proven bootloader
state-machine reasoning already implemented (and unit-tested) in the
sibling URTC-FLASHER tool's own flasher_protocol.py, adapted from CAN
framing to this project's real SPI framing - see bootloader_client.py.

Real link parameters (README.md section 10, docs/architecture.md section
3): SPI1, up to 50 MHz, Mode 0, MSB-first, a `HYDRA_DATA_READY` GPIO line
the STM32H745 asserts (output) when a frame is ready, 128-byte frames.

Both `spidev` and `gpiod` are imported lazily, only inside
`open_spi_transport()`, so `protocol.py`/`bootloader_client.py`'s
safety-relevant framing/state-machine logic (and every test of it) works
on a host without either installed - the exact same pattern already
established across this ecosystem's other lazily-imported hardware
transports (HYDRA-UMC-BRIDGE-CNC's pyserial, HYDRA-UMC-BRIDGE-LASER's
gpiod, ...).
"""

from __future__ import annotations

import secrets
from typing import Protocol

from .protocol import SPI_FRAME_SIZE, SpiOtaFrame


# The 128-byte frame carries 12 meaningful bytes; the first four bytes of the padding seal it (docs/SPI_FRAME_INTEGRITY.md, spi_frame_crc.h on the
# firmware side, tools/spi_frame.py as the reference): a marker, a sequence and a CRC-16/CCITT-FALSE of bytes 0 to 13, high byte first.
SEAL_MARKER = 0xA1
SEAL_OFFSET_MARKER = 12
SEAL_OFFSET_SEQUENCE = 13
SEAL_OFFSET_CRC = 14
SEAL_SPAN = 14


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def seal_frame(raw: bytes, sequence: int) -> bytes:
    """The frame with the marker, the sequence and the CRC-16 written into the padding."""
    if len(raw) != SPI_FRAME_SIZE:
        raise ValueError(f"SPI frame must be exactly {SPI_FRAME_SIZE} bytes, got {len(raw)}")
    sealed = bytearray(raw)
    sealed[SEAL_OFFSET_MARKER] = SEAL_MARKER
    sealed[SEAL_OFFSET_SEQUENCE] = sequence & 0xFF
    crc = crc16_ccitt_false(bytes(sealed[:SEAL_SPAN]))
    sealed[SEAL_OFFSET_CRC], sealed[SEAL_OFFSET_CRC + 1] = crc >> 8, crc & 0xFF
    return bytes(sealed)


def frame_seal_state(raw: bytes) -> str:
    """'unsealed' (the older padding), 'ok' or 'bad_crc'."""
    if raw[SEAL_OFFSET_MARKER] != SEAL_MARKER:
        return "unsealed"
    expected = (raw[SEAL_OFFSET_CRC] << 8) | raw[SEAL_OFFSET_CRC + 1]
    return "ok" if crc16_ccitt_false(bytes(raw[:SEAL_SPAN])) == expected else "bad_crc"


DEFAULT_READY_TIMEOUT_SECONDS = 0.5  # the longest transceive() waits for the gateway to listen again


class SpiOtaTransport(Protocol):
    """The minimal real interface bootloader_client.py depends on."""

    def transceive(self, frame: SpiOtaFrame) -> SpiOtaFrame: ...
    def wait_data_ready(self, timeout_seconds: float) -> bool: ...
    def close(self) -> None: ...


class _SpiDevice(Protocol):
    """What the transport asks of a spidev device (and of the fakes of the tests)."""

    def xfer2(self, data: list[int]) -> list[int]: ...
    def close(self) -> None: ...


class _ReadyLine(Protocol):
    """What the transport asks of the line that the board raises when it has an answer."""

    def event_wait(self, timeout: float) -> bool: ...
    def release(self) -> None: ...


class RealSpiOtaTransport:
    """Talks to a real STM32H745 over a real spidev + gpiod link.

    SPI is master-clocked from the CM5 side (bootloader_common.h's own
    comment: "SPI is master-clocked, so *something* has to go out every
    transaction regardless") - `transceive()` always both sends and
    receives a full 128-byte frame in one transaction, matching that real
    hardware behavior; it never sends without also reading whatever the
    STM32H745 clocked back.
    """

    def __init__(
        self,
        spi_device: _SpiDevice,
        data_ready_line: _ReadyLine,
        *,
        seal_requests: bool = True,
        last_sequence: int | None = None,
        ready_timeout_seconds: float = DEFAULT_READY_TIMEOUT_SECONDS,
    ):
        # After each transaction the gateway works on the frame and only then listens again, raising HYDRA_DATA_READY: a transfer sent before that is lost.
        # `transceive()` waits for that edge for at most `ready_timeout_seconds` (a board whose line is not wired only costs the timeout); 0 does not wait.
        self._ready_timeout = ready_timeout_seconds
        self._spi = spi_device
        self._data_ready_line = data_ready_line
        self._seal_requests = seal_requests
        # The firmware drops a frame whose sequence equals the last one it took. A bridge that restarts therefore starts at a random place instead of at zero again,
        # so its first request is not taken for a repeat of the last one of the process before (`last_sequence` fixes the place for a test).
        self._sequence = secrets.randbelow(256) if last_sequence is None else last_sequence & 0xFF

    def transceive(self, frame: SpiOtaFrame) -> SpiOtaFrame:
        raw_request = frame.to_bytes()
        if self._seal_requests:
            # every request is new for the firmware: the sequence moves on, so a retry by the caller is a new request, never a replay
            self._sequence = (self._sequence + 1) & 0xFF
            raw_request = seal_frame(raw_request, self._sequence)
        if self._ready_timeout > 0:
            self._data_ready_line.event_wait(0)  # drop the edges raised before this transaction
        raw_response = bytes(self._spi.xfer2(list(raw_request)))
        if self._ready_timeout > 0:
            self._data_ready_line.event_wait(self._ready_timeout)
        if len(raw_response) != SPI_FRAME_SIZE:
            raise OSError(f"SPI transfer returned {len(raw_response)} bytes, expected {SPI_FRAME_SIZE}")
        if frame_seal_state(raw_response) == "bad_crc":
            # the gateway seals what it sends; a sealed frame whose CRC does not match was damaged on the link
            raise OSError("SPI transfer returned a frame whose CRC does not match")
        try:
            return SpiOtaFrame.from_bytes(raw_response)
        except ValueError as error:
            # A line that floats or a board that is mid-reset answers with
            # bytes that are not a frame (dlc above 8, all 0xFF...): report it
            # like any other failed transfer instead of letting a ValueError
            # escape through the callers.
            raise OSError(f"SPI transfer returned a corrupt frame: {error}") from error

    def wait_data_ready(self, timeout_seconds: float) -> bool:
        event = self._data_ready_line.event_wait(timeout=timeout_seconds)
        return bool(event)

    def close(self) -> None:
        self._spi.close()
        self._data_ready_line.release()


def open_spi_transport(
    spi_device_path: str,
    data_ready_chip_path: str,
    data_ready_line_offset: int,
    *,
    spi_speed_hz: int = 10_000_000,
    ready_timeout_seconds: float = DEFAULT_READY_TIMEOUT_SECONDS,
) -> RealSpiOtaTransport:
    """Open a real SPI1 link + HYDRA_DATA_READY GPIO line. The only place
    this module imports spidev/gpiod.

    `spi_speed_hz` defaults to 10 MHz, not the documented 50 MHz ceiling
    (README.md section 10) - matching the same "conservative default until
    verified against real hardware" caution the C skeleton this replaces
    already used, not yet raised because no real STM32H745 board exists to
    verify a higher real clock against.

    Raises RuntimeError with a clear message if spidev/gpiod aren't
    installed, rather than letting an ImportError surface from deep inside
    this module.
    """

    try:
        import spidev  # type: ignore[import-untyped]
        import gpiod  # type: ignore[import-untyped]
        from gpiod.line import Direction, Edge  # type: ignore[import-untyped]
    except ImportError as error:
        raise RuntimeError(
            "spidev/gpiod are not installed - install them to talk to a real STM32H745 over SPI "
            "(this module's frame/state-machine logic works and is tested without them)"
        ) from error

    bus, device = _parse_spidev_path(spi_device_path)
    spi = spidev.SpiDev()
    spi.open(bus, device)
    spi.mode = 0
    spi.max_speed_hz = spi_speed_hz
    spi.bits_per_word = 8

    data_ready_request = gpiod.request_lines(
        data_ready_chip_path,
        consumer="hydra-umc-spi-bridge",
        config={data_ready_line_offset: gpiod.LineSettings(direction=Direction.INPUT, edge_detection=Edge.RISING)},
    )

    class _DataReadyLine:
        def event_wait(self, timeout: float) -> bool:
            if not data_ready_request.wait_edge_events(timeout=timeout):
                return False
            # wait_edge_events() only says an edge is pending; until the event
            # is read it stays pending and every later wait would return True
            # at once. Read (and drop) what is there.
            data_ready_request.read_edge_events()
            return True

        def release(self) -> None:
            data_ready_request.release()

    return RealSpiOtaTransport(spi, _DataReadyLine(), ready_timeout_seconds=ready_timeout_seconds)


def _parse_spidev_path(spi_device_path: str) -> tuple[int, int]:
    """"/dev/spidev0.0" -> (0, 0) - the real Linux spidev naming convention."""

    name = spi_device_path.rsplit("/", 1)[-1]
    if not name.startswith("spidev"):
        raise ValueError(f"expected a /dev/spidevBUS.DEVICE path, got {spi_device_path!r}")
    bus_str, _, device_str = name[len("spidev") :].partition(".")
    try:
        return int(bus_str), int(device_str)
    except ValueError as error:
        raise ValueError(f"expected a /dev/spidevBUS.DEVICE path, got {spi_device_path!r}") from error
