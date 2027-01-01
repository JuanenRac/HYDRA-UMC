# =============================================================================
# HYDRA-UMC - Real SPI-OTA bootloader client (CM5 side)
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see repo root LICENSE
# =============================================================================
"""Real SPI-OTA state machine: version query, and the full flash cycle.

Ports the real, already-proven state-machine reasoning from the sibling
URTC-FLASHER tool's own `flasher_protocol.py` (byte-for-byte CRC32/HMAC-
SHA256-verified against that project's real bootloader C, per its own
README) - adapted from CAN framing (a target CAN ID per step) to this
project's real SPI framing (a `frame_type` byte inside a fixed-target
`SpiOtaFrame`, per bootloader_common.h) - not a re-derived or guessed
protocol.

Every method here takes an already-open `SpiOtaTransport` (see
transport.py) rather than opening one itself, so this whole module is
unit-testable against an in-memory fake transport - no real SPI/GPIO/
STM32H745 hardware required to prove the state machine is correct.
"""

from __future__ import annotations

import hashlib
import hmac
import struct
import time
import zlib
from dataclasses import dataclass
from typing import Iterator

from . import image_header
from .protocol import (
    AUTHORIZE_DOWNGRADE_MAGIC,
    ENTER_BOOTLOADER_MAGIC,
    OFS_DATA,
    OFS_DOWNGRADE_NONCE_REQUEST,
    OFS_DOWNGRADE_NONCE_RESPONSE,
    OFS_DOWNGRADE_TOKEN,
    OFS_IMAGE_HEADER,
    OFS_END_UPDATE,
    OFS_CONFIRM_HEALTHY,
    OFS_ENTER_BOOTLOADER,
    OFS_BOOTLOADER_VERSION,
    OFS_ERROR_COUNTERS_RESPONSE,
    OFS_QUERY_ERROR_COUNTERS,
    OFS_HEARTBEAT,
    OFS_HMAC_CHUNK,
    OFS_PAGE_ACK,
    OFS_QUERY_VERSION,
    OFS_START_UPDATE,
    OFS_STATUS,
    OFS_VERSION_RESPONSE,
    STATUS_ERROR,
    STATUS_RECEIVING,
    STATUS_VERIFY_FAIL,
    STATUS_VERIFY_OK,
    SpiOtaFrame,
    poll_frame,
)
from .transport import SpiOtaTransport

# The `target` a manifest names for each board that the HYDRA-UMC bootloaders know (the names of the manifest schema: a short lowercase controller name).
TARGET_BY_HARDWARE_ID = {
    0x47343031: "g474",  # "G401": the Robot Controller Board
    0x48374334: "h745-cm4",  # "H7C4": the Kinematic Brain, CM4 core
    0x48374337: "h745-cm7",  # "H7C7": the Kinematic Brain, CM7 core
}

FLASH_PAGE_SIZE = 2048  # matches OFS_DATA's real 2 KB logical transfer-chunk size
ANSWER_POLLS = 5  # how many polls a query waits for its answer
START_TIMEOUT_SECONDS = 30.0  # the longest a bootloader may take to erase before it takes the image


def _ask(transport: SpiOtaTransport, request: SpiOtaFrame, wanted: int) -> SpiOtaFrame:
    """The answer of type `wanted` to `request`. On the SPI link the answer comes in a later transaction than the request (what comes back with the request
    belongs to the one before), so it is polled for; a transport with `synchronous_answers` returns it at once. The last frame read when it never came."""

    answer = transport.transceive(request)
    if getattr(transport, "synchronous_answers", False) and answer.frame_type == wanted:
        return answer
    for _ in range(ANSWER_POLLS):
        answer = transport.transceive(poll_frame(request.target_tier, request.target_slot, wanted))
        if answer.frame_type == wanted:
            break
    return answer


@dataclass(frozen=True)
class VersionInfo:
    online: bool
    is_bootloader: bool = False
    hardware_id: int = 0
    firmware_major: int = 0
    firmware_minor: int = 0
    firmware_patch: int | None = None  # None: the board did not say (a bootloader older than the five-byte frame, or an application)


def query_version(transport: SpiOtaTransport, target_tier: int, target_slot: int) -> VersionInfo:
    """Real VERSION_QUERY/VERSION_RESPONSE round trip - mirrors URTC-FLASHER's
    own query_version(), adapted to SPI framing."""

    request = SpiOtaFrame(target_tier, target_slot, OFS_QUERY_VERSION, 1, b"\x00")
    try:
        response = _ask(transport, request, OFS_VERSION_RESPONSE)
    except (OSError, ValueError):
        return VersionInfo(online=False)
    if response.frame_type != OFS_VERSION_RESPONSE or response.dlc < 8:
        return VersionInfo(online=False)
    is_bootloader = response.payload[0] == 0x01
    hardware_id = struct.unpack(">I", response.payload[1:5])[0]
    firmware_major = struct.unpack(">H", response.payload[5:7])[0]
    firmware_minor = response.payload[7]
    firmware_patch = None
    if is_bootloader:
        extra = _bootloader_frame(transport, target_tier, target_slot)
        if extra is not None and extra.dlc >= 5:
            firmware_patch = struct.unpack(">H", extra.payload[3:5])[0]
    return VersionInfo(True, is_bootloader, hardware_id, firmware_major, firmware_minor, firmware_patch)


def _bootloader_frame(transport: SpiOtaTransport, target_tier: int, target_slot: int) -> SpiOtaFrame | None:
    """The frame of the bootloader version (0x0A), or None. The query says it wants this one (payload 1): an H757 core answers one frame per request."""

    try:
        response = _ask(transport, SpiOtaFrame(target_tier, target_slot, OFS_QUERY_VERSION, 1, b"\x01"), OFS_BOOTLOADER_VERSION)
    except (OSError, ValueError):
        return None
    if response.frame_type != OFS_BOOTLOADER_VERSION or response.dlc < 3:
        return None
    return response


def query_bootloader_version(transport: SpiOtaTransport, target_tier: int, target_slot: int) -> tuple[int, int, int] | None:
    """The version (major, minor, patch) of the bootloader binary itself, which a bootloader sends in a frame of its own (0x0A).
    None when the board does not answer, answers with something else or is not in its bootloader: no version is invented."""

    response = _bootloader_frame(transport, target_tier, target_slot)
    if response is None:
        return None
    return (response.payload[0], response.payload[1], response.payload[2])


def parse_version(text: str) -> tuple[int, ...]:
    """'0.2.0' or '0.2.0.1' as a tuple of integers; ValueError for anything else (the manifest schema allows three or four numbers)."""

    parts = text.split(".")
    if len(parts) not in (3, 4) or not all(part.isascii() and part.isdigit() for part in parts):
        raise ValueError(f"a version is MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH.BUILD, got {text!r}")
    return tuple(int(part) for part in parts)


def check_manifest_requirements(hardware_id: int, min_bootloader: str | None, target: str | None) -> str | None:
    """What of a manifest can be checked before the board is touched: the reason the update must be refused, or None. A manifest without the
    fields asks for nothing (both are optional in the schema)."""

    if target is not None:
        known = TARGET_BY_HARDWARE_ID.get(hardware_id)
        if known != target:
            board = known if known is not None else f"hardware id 0x{hardware_id:08X}"
            return f"the manifest is for the target {target!r} but the board is {board!r}"
    if min_bootloader is not None:
        try:
            parse_version(min_bootloader)
        except ValueError as error:
            return str(error)
    return None


@dataclass(frozen=True)
class ErrorCounters:
    """The transmit and receive error counters of the CAN controller of a board (0 to 255 and 0 to 127; 128 or more is error passive, 256 bus off)."""

    online: bool
    tec: int = 0
    rec: int = 0


def query_error_counters(transport: SpiOtaTransport, target_tier: int, target_slot: int) -> ErrorCounters:
    """Asks a board (bootloader or application) for the error counters of its CAN controller. A board that does not answer, or answers with
    something else, is offline: no counters are invented."""

    request = SpiOtaFrame(target_tier, target_slot, OFS_QUERY_ERROR_COUNTERS, 1, b"\x00")
    try:
        response = _ask(transport, request, OFS_ERROR_COUNTERS_RESPONSE)
    except (OSError, ValueError):
        return ErrorCounters(online=False)
    if response.frame_type != OFS_ERROR_COUNTERS_RESPONSE or response.dlc < 2:
        return ErrorCounters(online=False)
    return ErrorCounters(True, response.payload[0], response.payload[1])


def confirm_healthy(transport: SpiOtaTransport, target_tier: int, target_slot: int) -> bool:
    """Tells a bootloader that the application it started is healthy, which sets its count of unconfirmed starts back to 0. A board parked in the bootloader after repeated
    watchdog resets (heartbeat STATUS_ROLLBACK_SUSPECT) is let go by this once somebody has looked at it; the bootloader answers nothing, so a True only says the frame was
    sent. The bootloader only listens for it in its start-up window or while it is parked, so send it while the target is in the bootloader. False when the transport fails."""

    request = SpiOtaFrame(target_tier, target_slot, OFS_CONFIRM_HEALTHY, 1, b"\x00")
    try:
        transport.transceive(request)
    except (OSError, ValueError):
        return False
    return True


@dataclass(frozen=True)
class FlashProgress:
    phase: str  # "entering_bootloader" | "transferring" | "verifying" | "done" | "error"
    pages_sent: int
    pages_total: int
    percent: int
    error: str | None = None


class SpiOtaFlasher:
    """Real ENTER_BOOTLOADER -> START_UPDATE -> HMAC_CHUNK (x4 for an HMAC, x8 for an Ed25519 signature) -> DATA (page
    by page) -> END_UPDATE -> STATUS verify cycle. Mirrors the sibling
    URTC-FLASHER tool's own `URTCFlasher` state machine (see this module's
    own docstring), adapted to SPI framing.

    `hmac_key` is the key of the URTC bootloaders behind the relay, which still authenticate an image with an HMAC. The HYDRA-UMC
    bootloaders verify an Ed25519 signature instead, and this class never holds the key that makes one: the signature is passed to
    `flash(signature=...)`, or made on demand by `image_signer` (and, for a downgrade, `downgrade_signer`)."""

    def __init__(
        self,
        transport: SpiOtaTransport,
        hmac_key: bytes,
        *,
        image_signer: image_header.ImageSigner | None = None,
        downgrade_signer: image_header.DowngradeSigner | None = None,
    ):
        self._transport = transport
        self._hmac_key = hmac_key
        self._image_signer = image_signer
        self._downgrade_signer = downgrade_signer

    def flash(
        self,
        target_tier: int,
        target_slot: int,
        hardware_id: int,
        firmware: bytes,
        version_major: int,
        version_minor: int,
        *,
        version_patch: int = 0,
        allow_downgrade: bool = False,
        downgrade_from: tuple[int, int, int] | None = None,
        signature: bytes | None = None,
        header: bytes | None = None,
        rollback_counter: int | None = None,
        key_id: bytes | None = None,
        page_timeout_seconds: float = 3.0,
        start_timeout_seconds: float = START_TIMEOUT_SECONDS,
        min_bootloader: str | None = None,
        target: str | None = None,
    ) -> Iterator[FlashProgress]:
        """Flash `firmware` to the board. The HYDRA-UMC bootloaders (image_header.is_signed_header_target) take a signed 64-byte header
        of format 2 with the full version (major.minor.patch) and accept only an image strictly newer than the installed one. The header
        is `header` (the <image>.hdr2 of the release, refused when it does not describe this image) or is built from `rollback_counter`
        and `key_id`; with neither nothing is sent. The 64-byte Ed25519 `signature` of that header and image (<image>.sig2, made on the
        machine that holds the private seed) is sent as it is; without it `image_signer` is asked for it. To go back to an older one
        `downgrade_from` must give the installed (major, minor, patch): the board is asked for a nonce and `downgrade_signer` signs a
        token bound to this session, those two versions and this image. `allow_downgrade` is the old constant-magic frame: only the
        URTC bootloaders behind the relay still understand it, and for a HYDRA-UMC one it is refused here rather than sent.

        `target` and `min_bootloader` are what the update manifest says (both optional; absent means no check). A manifest for another
        controller is refused before the board is touched. One that needs a newer bootloader than the board has is refused after the board has
        entered its bootloader (the only state that can tell its version) and before a single byte of the image is sent; a bootloader
        whose version cannot be read is refused too, never assumed to be new enough.

        A HYDRA-UMC bootloader erases its staging area after START_UPDATE and loses what is sent meanwhile: nothing more goes out until it
        reports that it is receiving, for at most `start_timeout_seconds` (0 does not wait)."""
        pages_total = max(1, -(-len(firmware) // FLASH_PAGE_SIZE))  # ceil division
        refusal = check_manifest_requirements(hardware_id, min_bootloader, target)
        if refusal is not None:
            yield FlashProgress("error", 0, pages_total, 0, refusal)
            return
        signed = image_header.is_signed_header_target(hardware_id)
        version = (version_major, version_minor, version_patch)
        if signed and allow_downgrade and downgrade_from is None:
            yield FlashProgress("error", 0, pages_total, 0, "a downgrade of a HYDRA-UMC board needs the installed version (downgrade_from)")
            return
        digest = b""
        if signed:
            if header is not None and (rollback_counter is not None or key_id is not None):
                yield FlashProgress("error", 0, pages_total, 0, "give the header of the image, or its rollback counter and key id, not both")
                return
            if header is None and (rollback_counter is None or key_id is None):
                yield FlashProgress("error", 0, pages_total, 0, "a HYDRA-UMC board needs the header of the image (<image>.hdr2), or the rollback counter and the key id it was signed with")
                return
            try:
                if header is None:
                    assert rollback_counter is not None and key_id is not None  # refused above without them
                    header = image_header.build_header(hardware_id, version, firmware, rollback_counter, key_id)
                else:
                    image_header.check_header(header, hardware_id, version, firmware)
            except image_header.ImageHeaderError as error:
                yield FlashProgress("error", 0, pages_total, 0, str(error))
                return
            digest = image_header.image_digest(header, firmware)
            if signature is None and self._image_signer is not None:
                signature = self._image_signer(header, firmware, digest)
            if signature is None:
                yield FlashProgress("error", 0, pages_total, 0, "a HYDRA-UMC board needs the Ed25519 signature of the image: this side holds no signing key (it is the <image>.sig2 of the release)")
                return
            if len(signature) != image_header.SIGNATURE_SIZE:
                yield FlashProgress("error", 0, pages_total, 0, f"the signature is {image_header.SIGNATURE_SIZE} bytes, got {len(signature)}")
                return
            if downgrade_from is not None and self._downgrade_signer is None:
                yield FlashProgress("error", 0, pages_total, 0, "a downgrade of a HYDRA-UMC board needs a signer for the token of the session: this side holds no signing key")
                return
        else:
            header = b""
            signature = hmac.new(self._hmac_key, firmware, hashlib.sha256).digest()

        yield FlashProgress("entering_bootloader", 0, pages_total, 0)
        self._send(target_tier, target_slot, OFS_ENTER_BOOTLOADER, ENTER_BOOTLOADER_MAGIC)
        time.sleep(0.8)  # matches URTC-FLASHER's own real post-reset settle delay

        if min_bootloader is not None:
            installed_bootloader = query_bootloader_version(self._transport, target_tier, target_slot)
            if installed_bootloader is None:
                yield FlashProgress("error", 0, pages_total, 1, "the version of the bootloader could not be read, so the minimum bootloader of the manifest cannot be checked")
                return
            needed = parse_version(min_bootloader)
            if installed_bootloader + (0,) * (len(needed) - len(installed_bootloader)) < needed:
                have = ".".join(str(part) for part in installed_bootloader)
                yield FlashProgress("error", 0, pages_total, 1, f"the manifest needs a bootloader of at least {min_bootloader} and the board has {have}")
                return

        if allow_downgrade and not signed:
            self._send(target_tier, target_slot, 0x0D, AUTHORIZE_DOWNGRADE_MAGIC)  # OFS_AUTHORIZE_DOWNGRADE (URTC bootloaders only)

        size_and_hwid = struct.pack(">II", len(firmware), hardware_id)
        self._send(target_tier, target_slot, OFS_START_UPDATE, size_and_hwid)
        if signed and start_timeout_seconds > 0:
            problem = self._wait_until_receiving(target_tier, target_slot, start_timeout_seconds)
            if problem is not None:
                yield FlashProgress("error", 0, pages_total, 2, problem)
                return

        for chunk_index in range(len(signature) // 8):  # 4 chunks of an HMAC, 8 of an Ed25519 signature
            chunk = signature[chunk_index * 8 : (chunk_index + 1) * 8]
            self._send(target_tier, target_slot, OFS_HMAC_CHUNK, chunk)

        if signed:
            for chunk_index in range(image_header.HEADER_CHUNKS):
                self._send(target_tier, target_slot, OFS_IMAGE_HEADER, header[chunk_index * 8 : (chunk_index + 1) * 8])
            if downgrade_from is not None:
                token = self._downgrade_token(target_tier, target_slot, downgrade_from, version, digest)
                if token is None:
                    yield FlashProgress("error", 0, pages_total, 2, "the board did not give the nonce of this session")
                    return
                for chunk_index in range(image_header.TOKEN_CHUNKS):
                    self._send(target_tier, target_slot, OFS_DOWNGRADE_TOKEN, token[chunk_index * 8 : (chunk_index + 1) * 8])

        for page_index in range(pages_total):
            page = firmware[page_index * FLASH_PAGE_SIZE : (page_index + 1) * FLASH_PAGE_SIZE]
            if not self._send_page_and_wait_ack(target_tier, target_slot, page_index, page, page_timeout_seconds):
                yield FlashProgress("error", page_index, pages_total, 5 + round(page_index / pages_total * 80), "page ack timeout")
                return
            percent = 5 + round((page_index + 1) / pages_total * 80)
            yield FlashProgress("transferring", page_index + 1, pages_total, percent)

        crc32 = zlib.crc32(firmware) & 0xFFFFFFFF
        end_payload = struct.pack(">IHH", crc32, version_major, version_minor)
        self._send(target_tier, target_slot, OFS_END_UPDATE, end_payload)

        yield FlashProgress("verifying", pages_total, pages_total, 90)
        outcome = self._wait_for_status(target_tier, target_slot, timeout_seconds=10.0)
        if outcome != STATUS_VERIFY_OK:
            reason = "verify failed" if outcome == STATUS_VERIFY_FAIL else "no verify response"
            yield FlashProgress("error", pages_total, pages_total, 90, reason)
            return

        yield FlashProgress("done", pages_total, pages_total, 100)

    def _downgrade_token(self, target_tier: int, target_slot: int, installed: tuple[int, int, int], target: tuple[int, int, int], digest: bytes) -> bytes | None:
        """Asks the board for the nonce of this session (a half at a time: a frame carries 8 bytes) and has the token for it signed."""
        nonce = b""
        for half in (0, 1):
            self._send(target_tier, target_slot, OFS_DOWNGRADE_NONCE_REQUEST, bytes([half]))
            answer = None
            for _ in range(20):
                response = self._transport.transceive(SpiOtaFrame(target_tier, target_slot, OFS_DOWNGRADE_NONCE_RESPONSE, 0))
                if response.frame_type == OFS_DOWNGRADE_NONCE_RESPONSE and response.dlc == 8:
                    answer = bytes(response.payload[:8])
                    break
            if answer is None:
                return None
            nonce += answer
        assert self._downgrade_signer is not None
        token = self._downgrade_signer(nonce, installed, target, digest)
        return token if len(token) == image_header.SIGNATURE_SIZE else None

    def _send_page_and_wait_ack(
        self, target_tier: int, target_slot: int, page_index: int, page: bytes, timeout_seconds: float
    ) -> bool:
        for offset in range(0, max(len(page), 1), 8):
            chunk = page[offset : offset + 8] or b""
            self._send(target_tier, target_slot, OFS_DATA, chunk)
        deadline = time.monotonic() + timeout_seconds
        while time.monotonic() < deadline:
            response = self._transport.transceive(poll_frame(target_tier, target_slot, OFS_PAGE_ACK))
            if response.frame_type == OFS_PAGE_ACK and response.dlc >= 4:
                acked_index = struct.unpack(">I", response.payload[:4])[0]
                if acked_index == page_index:
                    return True
        return False

    def _wait_until_receiving(self, target_tier: int, target_slot: int, timeout_seconds: float) -> str | None:
        """Polls until the bootloader says it takes the image; the reason to stop otherwise. A board that is busy erasing does not answer, so a failed
        transfer or an error status is asked again until the time is up."""
        deadline = time.monotonic() + timeout_seconds
        while True:
            try:
                response = self._transport.transceive(poll_frame(target_tier, target_slot, OFS_STATUS))
            except OSError:
                response = None
            if response is not None and response.frame_type in (OFS_STATUS, OFS_HEARTBEAT) and response.dlc >= 1:
                if response.payload[0] == STATUS_RECEIVING:
                    return None
                if response.payload[0] == STATUS_VERIFY_FAIL:
                    return "the board refused the update"
            if time.monotonic() >= deadline:
                return "the board did not say it was ready for the image"

    def _wait_for_status(self, target_tier: int, target_slot: int, timeout_seconds: float) -> int:
        deadline = time.monotonic() + timeout_seconds
        while time.monotonic() < deadline:
            response = self._transport.transceive(poll_frame(target_tier, target_slot, OFS_STATUS))
            if response.frame_type in (OFS_STATUS, OFS_HEARTBEAT) and response.dlc >= 1:
                status = response.payload[0]
                if status in (STATUS_VERIFY_OK, STATUS_VERIFY_FAIL, STATUS_ERROR):
                    return status
        return STATUS_ERROR

    def _send(self, target_tier: int, target_slot: int, frame_type: int, payload: bytes) -> None:
        self._transport.transceive(SpiOtaFrame(target_tier, target_slot, frame_type, len(payload), payload))
